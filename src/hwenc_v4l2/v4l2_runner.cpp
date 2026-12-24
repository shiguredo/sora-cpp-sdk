#include "sora/hwenc_v4l2/v4l2_runner.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <iterator>
#include <utility>

// Linux
#include <poll.h>
#include <sys/ioctl.h>

// WebRTC
#include <modules/video_coding/include/video_error_codes.h>
#include <rtc_base/logging.h>
#include <rtc_base/time_utils.h>

namespace sora {

V4L2Runner::~V4L2Runner() {
  abort_poll_ = true;
  thread_.Finalize();
}

std::shared_ptr<V4L2Runner> V4L2Runner::Create(
    std::string name,
    int fd,
    int src_count,
    int src_memory,
    int dst_memory,
    std::function<void()> on_change_resolution,
    std::optional<IndependentOutput> independent_output) {
  auto p = std::make_shared<V4L2Runner>();
  p->name_ = name;
  p->fd_ = fd;
  p->src_count_ = src_count;
  p->src_memory_ = src_memory;
  p->dst_memory_ = dst_memory;
  p->independent_output_ = independent_output;

  if (on_change_resolution) {
    v4l2_event_subscription sub = {};
    sub.type = V4L2_EVENT_SOURCE_CHANGE;
    if (ioctl(fd, VIDIOC_SUBSCRIBE_EVENT, &sub) < 0) {
      RTC_LOG(LS_ERROR) << "Failed to subscribe to V4L2_EVENT_SOURCE_CHANGE";
      return nullptr;
    }
    p->on_change_resolution_ = on_change_resolution;
  }

  p->abort_poll_ = false;
  p->thread_ = webrtc::PlatformThread::SpawnJoinable(
      [p = p.get()]() { p->PollProcess(); }, "PollThread",
      webrtc::ThreadAttributes().SetPriority(webrtc::ThreadPriority::kHigh));
  for (int i = 0; i < src_count; i++) {
    p->ReturnAvailableOutputBuffer(i);
  }
  return p;
}

int V4L2Runner::Enqueue(v4l2_buffer* v4l2_buf, OnCompleteCallback on_complete) {
  const int64_t timestamp_us = BufferTimestampUs(v4l2_buf);
  // 登録の破棄に伴うフレームの解放はロックの外で行う。
  OnCompleteCallback expired;
  // QBUF 直後に CAPTURE が届いても、登録が完了するまでは取り出させない。
  std::lock_guard<std::mutex> lock(registrations_mutex_);
  if (ioctl(fd_, VIDIOC_QBUF, v4l2_buf) < 0) {
    RTC_LOG(LS_ERROR) << __func__ << "  Failed to queue output buffer: error="
                      << strerror(errno);
    // VIDIOC_QBUF に失敗したバッファはデバイスに渡っていないので、DQBUF では
    // 返却されない。そのままでは利用可能なバッファが減り続けるため、ここで
    // 再利用可能に戻す
    ReturnAvailableOutputBuffer(v4l2_buf->index);
    return WEBRTC_VIDEO_CODEC_ERROR;
  }

  registrations_.push_back({timestamp_us, std::move(on_complete)});
  // 結果が連続して省略されても入力フレームを無制限に保持しない。
  // 処理中の入力と受け取り待ちの結果の両方に対応できる本数を残す。
  if (independent_output_) {
    const size_t limit = src_count_ + independent_output_->capture_buffer_count;
    if (registrations_.size() > limit) {
      expired = std::move(registrations_.front().on_complete);
      registrations_.pop_front();
    }
  }
  enqueued_count_++;
  RTC_LOG(LS_INFO) << "[POLL][" << name_
                   << "] Enqueue: index=" << v4l2_buf->index
                   << " timestamp_us=" << timestamp_us;
  return WEBRTC_VIDEO_CODEC_OK;
}

V4L2Runner::OnCompleteCallback V4L2Runner::TakeCallback(int64_t timestamp_us) {
  // 登録が保持しているフレームの解放時には別のデバイスに QBUF することが
  // あるため、対象の登録だけを切り離してロックの外で破棄する。
  std::list<Registration> completed;
  bool matched = false;
  {
    std::lock_guard<std::mutex> lock(registrations_mutex_);
    auto it = std::find_if(registrations_.begin(), registrations_.end(),
                           [timestamp_us](const Registration& r) {
                             return r.timestamp_us == timestamp_us;
                           });
    if (it == registrations_.end()) {
      // 独立回収では保持上限を超えた古い結果が遅れて届くことがある。
      // 入出力が対になる場合だけ、対応付けをやり直すために全登録を破棄する。
      if (!independent_output_) {
        completed.swap(registrations_);
      }
    } else {
      matched = true;
      completed.splice(completed.end(), registrations_, registrations_.begin(),
                       std::next(it));
    }
  }
  if (!matched) {
    if (!completed.empty()) {
      discarded_count_ += static_cast<int>(completed.size());
      RTC_LOG(LS_WARNING) << "[POLL][" << name_
                          << "] Pairing is out of sync. Discarded "
                          << completed.size()
                          << " frame(s): capture timestamp_us=" << timestamp_us;
    }
    return nullptr;
  }
  // 入力順に結果が返るため、一致した登録より前の入力はスキップされている。
  if (completed.size() > 1) {
    discarded_count_ += static_cast<int>(completed.size() - 1);
    RTC_LOG(LS_WARNING) << "[POLL][" << name_ << "] Discarded "
                        << (completed.size() - 1)
                        << " frame(s): capture timestamp_us=" << timestamp_us
                        << " discarded timestamp_us="
                        << completed.front().timestamp_us;
  }
  return std::move(completed.back().on_complete);
}

size_t V4L2Runner::PendingCount() {
  std::lock_guard<std::mutex> lock(registrations_mutex_);
  return registrations_.size();
}

std::optional<int> V4L2Runner::PopAvailableBufferIndex() {
  return output_buffers_available_.pop();
}

void V4L2Runner::ReturnAvailableOutputBuffer(int index) {
  output_buffers_available_.push(index);
}

int64_t V4L2Runner::BufferTimestampUs(const v4l2_buffer* v4l2_buf) {
  return (int64_t)v4l2_buf->timestamp.tv_sec * webrtc::kNumMicrosecsPerSec +
         v4l2_buf->timestamp.tv_usec;
}

// デバイスが出力した capture バッファをデバイスに戻す。
//
// on_complete に渡す on_next と、対応する登録が無かった場合の再エンキューで使う。
void V4L2Runner::EnqueueCaptureBuffer(int fd, v4l2_buffer* v4l2_buf) {
  // 呼び出し元の v4l2_buf が持つ planes は呼び出し元のスタックを指しているため、
  // この関数のスタックに用意した planes を指し直してから QBUF する
  v4l2_buffer v4l2_capture_buf = *v4l2_buf;
  v4l2_plane planes[VIDEO_MAX_PLANES] = {};
  v4l2_capture_buf.m.planes = planes;
  if (ioctl(fd, VIDIOC_QBUF, &v4l2_capture_buf) < 0) {
    RTC_LOG(LS_ERROR) << "Failed to enqueue capture buffer: error="
                      << strerror(errno);
  }
}

void V4L2Runner::PollProcess() {
  // エンコーダーは入力を消費しても、レート制御で符号化結果を省くことがある。
  // POLLOUT は OUTPUT の返却、POLLIN は CAPTURE の到着を表す。
  const short output_event = independent_output_ ? POLLOUT : POLLIN;
  // CAPTURE が来ないまま OUTPUT バッファを使い切った状態を検出するための時刻。
  int64_t last_stall_log_ms = 0;
  while (true) {
    RTC_LOG(LS_VERBOSE) << "[POLL][" << name_ << "] Start poll";
    pollfd p = {fd_, POLLIN | POLLPRI, 0};
    p.events |= output_event;
    int ret = poll(&p, 1, 500);
    if (abort_poll_ && (independent_output_ ||
                        output_buffers_available_.size() == src_count_)) {
      break;
    }
    if (ret == -1) {
      if (errno == EINTR) {
        continue;
      }
      RTC_LOG(LS_ERROR) << "[POLL][" << name_
                        << "] unexpected error ret=" << ret;
      break;
    }
    if (ret == 0 && PendingCount() > 0 &&
        output_buffers_available_.size() == 0) {
      // 入力はデバイスに渡っているが、CAPTURE が返ってこず、OUTPUT バッファも
      // 戻っていない状態。スキップが起きていれば、この状態が続く。
      int64_t now_ms = webrtc::TimeMillis();
      if (now_ms - last_stall_log_ms >= 2000) {
        last_stall_log_ms = now_ms;
        RTC_LOG(LS_WARNING)
            << "[POLL][" << name_ << "] No capture: pending=" << PendingCount()
            << " available_output=" << output_buffers_available_.size()
            << " enqueued=" << enqueued_count_
            << " reaped_output=" << reaped_output_count_
            << " captures=" << capture_count_
            << " discarded=" << discarded_count_;
      }
    }
    if (p.revents & POLLPRI) {
      RTC_LOG(LS_VERBOSE) << "[POLL][" << name_ << "] Polled POLLPRI";
      if (on_change_resolution_) {
        v4l2_event event = {};
        if (ioctl(fd_, VIDIOC_DQEVENT, &event) < 0) {
          RTC_LOG(LS_ERROR)
              << "[POLL][" << name_ << "] Failed dequeing an event";
          break;
        }
        if (event.type == V4L2_EVENT_SOURCE_CHANGE &&
            (event.u.src_change.changes & V4L2_EVENT_SRC_CH_RESOLUTION) != 0) {
          RTC_LOG(LS_VERBOSE) << "On change resolution";
          on_change_resolution_();
        }
      }
    }
    if (p.revents & output_event) {
      v4l2_buffer v4l2_buf = {};
      v4l2_buf.type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
      v4l2_buf.memory = src_memory_;
      v4l2_buf.length = 1;
      v4l2_plane planes[VIDEO_MAX_PLANES] = {};
      v4l2_buf.m.planes = planes;
      RTC_LOG(LS_VERBOSE) << "[POLL][" << name_ << "] DQBUF output";
      int ret = ioctl(fd_, VIDIOC_DQBUF, &v4l2_buf);
      if (ret == 0) {
        reaped_output_count_++;
        RTC_LOG(LS_INFO) << "[POLL][" << name_
                         << "] Reaped output: index=" << v4l2_buf.index
                         << " timestamp_us=" << BufferTimestampUs(&v4l2_buf);
        ReturnAvailableOutputBuffer(v4l2_buf.index);
      } else if (errno != EAGAIN) {
        RTC_LOG(LS_ERROR) << "[POLL][" << name_
                          << "] Failed to dequeue output buffer: error="
                          << strerror(errno);
      }
    }
    if (p.revents & POLLIN) {
      RTC_LOG(LS_VERBOSE) << "[POLL][" << name_ << "] Polled POLLIN";
      v4l2_buffer v4l2_buf = {};
      v4l2_plane planes[VIDEO_MAX_PLANES] = {};
      v4l2_buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
      v4l2_buf.memory = V4L2_MEMORY_MMAP;
      v4l2_buf.length = 1;
      v4l2_buf.m.planes = planes;
      RTC_LOG(LS_VERBOSE) << "[POLL][" << name_ << "] DQBUF capture";
      ret = ioctl(fd_, VIDIOC_DQBUF, &v4l2_buf);
      if (ret != 0) {
        if (errno == EAGAIN) {
          continue;
        }
        RTC_LOG(LS_ERROR) << "[POLL][" << name_
                          << "] Failed to dequeue capture buffer: error="
                          << strerror(errno);
      } else {
        if (abort_poll_) {
          break;
        }

        int64_t capture_timestamp_us = BufferTimestampUs(&v4l2_buf);
        capture_count_++;
        RTC_LOG(LS_INFO) << "[POLL][" << name_
                         << "] Capture: index=" << v4l2_buf.index
                         << " timestamp_us=" << capture_timestamp_us
                         << " pending=" << PendingCount();
        auto on_complete = TakeCallback(capture_timestamp_us);

        int fd = fd_;
        if (!on_complete) {
          // 一致する登録が無いので、この capture バッファをデバイスに戻す
          RTC_LOG(LS_WARNING)
              << "[POLL][" << name_ << "] No matching input frame."
              << " Requeue the capture buffer:"
              << " capture timestamp_us=" << capture_timestamp_us;
          EnqueueCaptureBuffer(fd, &v4l2_buf);
        } else {
          on_complete(&v4l2_buf, [fd, v4l2_buf]() mutable {
            EnqueueCaptureBuffer(fd, &v4l2_buf);
          });
        }
      }
      RTC_LOG(LS_VERBOSE) << "[POLL][" << name_ << "] Completed POLLIN";
    }
  }
  RTC_LOG(LS_INFO) << "[POLL][" << name_
                   << "] Summary: enqueued=" << enqueued_count_
                   << " reaped_output=" << reaped_output_count_
                   << " captures=" << capture_count_
                   << " discarded=" << discarded_count_;
}

}  // namespace sora
