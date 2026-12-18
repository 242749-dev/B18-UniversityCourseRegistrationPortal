#ifndef B18_IPC_PIPE_CHANNEL_H
#define B18_IPC_PIPE_CHANNEL_H

#include "ipc/message.h"

#include <cerrno>
#include <cstddef>
#include <unistd.h>
#include <utility>

namespace b18::ipc {

class FileDescriptor {
public:
    explicit FileDescriptor(int value = -1) : value_(value) {}
    ~FileDescriptor() { reset(); }
    FileDescriptor(FileDescriptor&& other) noexcept : value_(other.release()) {}
    FileDescriptor& operator=(FileDescriptor&& other) noexcept
    {
        reset(other.release());
        return *this;
    }

    int get() const { return value_; }
    explicit operator bool() const { return value_ >= 0; }
    int release() { return std::exchange(value_, -1); }
    void reset(int value = -1)
    {
        if (value_ >= 0) {
            close(value_);
        }
        value_ = value;
    }

private:
    int value_;
};

enum class IoResult { FrameReady, WouldBlock, Closed, Truncated, Error };

class FrameReader {
public:
    IoResult next(int fd)
    {
        while (used_ < frame_.size()) {
            const auto count = read(fd, frame_.data() + used_, frame_.size() - used_);
            if (count > 0) {
                used_ += static_cast<std::size_t>(count);
            } else if (count == 0) {
                return std::exchange(used_, 0) == 0 ? IoResult::Closed : IoResult::Truncated;
            } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
                return IoResult::WouldBlock;
            } else if (errno != EINTR) {
                used_ = 0;
                return IoResult::Error;
            }
        }
        used_ = 0;
        return IoResult::FrameReady;
    }

    const Frame& frame() const { return frame_; }
    void reset() { used_ = 0; }

private:
    Frame frame_{};
    std::size_t used_ = 0;
};

// A frame fits in PIPE_BUF, so a nonblocking pipe accepts it in one write or
// leaves it intact for a retry. Both endpoints suppress SIGPIPE.
inline IoResult writeFrame(int fd, const Frame& frame)
{
    ssize_t count;
    do {
        count = write(fd, frame.data(), frame.size());
    } while (count < 0 && errno == EINTR);
    if (count == static_cast<ssize_t>(frame.size())) {
        return IoResult::FrameReady;
    }
    if (count < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
        return IoResult::WouldBlock;
    }
    return count < 0 && errno == EPIPE ? IoResult::Closed : IoResult::Error;
}

} // namespace b18::ipc

#endif
