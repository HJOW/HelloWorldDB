// POSIX 비동기 TCP 전송 구현이다. 4바이트 빅엔디언 프레임과 poll 기반 시간 제한을 처리한다.
#include "hwdbodbc/protocol.hpp"
#include <arpa/inet.h>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <mutex>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

namespace hwdbodbc {
namespace {
using Clock = std::chrono::steady_clock;

void ignore_sigpipe() {
    static std::once_flag once;
    std::call_once(once, [] { std::signal(SIGPIPE, SIG_IGN); });
}

void close_socket(int fd) noexcept {
    if (fd >= 0) {
#ifdef SO_NOSIGPIPE
        static_cast<void>(fd);
#endif
        ::close(fd);
    }
}

int send_flags() noexcept {
#ifdef MSG_NOSIGNAL
    return MSG_NOSIGNAL;
#else
    return 0;
#endif
}

int remaining_ms(TransportDeadline deadline) {
    if (deadline == TransportDeadline::max()) return -1;
    const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count();
    return remaining <= 0 ? 0 : static_cast<int>(remaining);
}

class TcpTransport final : public Transport {
    int socket_ = -1;
    std::atomic<bool> stopped_{false};
    void ready(bool write, TransportDeadline deadline) {
        while (!stopped_) {
            if (deadline != TransportDeadline::max() && Clock::now() >= deadline)
                throw DriverError("HYT01", "Socket transfer timeout expired.");
            pollfd descriptor{socket_, static_cast<short>(write ? POLLOUT : POLLIN), 0};
            const auto rc = ::poll(&descriptor, 1, remaining_ms(deadline) < 0 ? 100 : remaining_ms(deadline));
            if (rc > 0) {
                if (descriptor.revents & (POLLERR | POLLHUP | POLLNVAL))
                    throw DriverError("08S01", "Connection interrupted during frame transfer.", 8006);
                return;
            }
            if (rc < 0 && errno != EINTR) throw DriverError("08S01", "Socket polling failed.", errno);
        }
        throw DriverError("08S01", "Connection was closed.", 8006);
    }
    void transfer(char* data, std::size_t size, bool write, TransportDeadline deadline = TransportDeadline::max()) {
        std::size_t offset = 0;
        while (offset < size) {
            ready(write, deadline);
            const auto count = static_cast<ssize_t>((std::min)(size - offset, static_cast<std::size_t>(INT32_MAX)));
            ssize_t rc;
            if (write) {
                rc = ::send(socket_, data + offset, static_cast<std::size_t>(count), send_flags());
            } else {
                rc = ::recv(socket_, data + offset, static_cast<std::size_t>(count), 0);
            }
            if (rc > 0) { offset += static_cast<std::size_t>(rc); continue; }
            if (rc == 0 && !write) throw DriverError("08S01", "Connection interrupted during frame transfer.", 8006);
            if (rc < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) continue;
            throw DriverError("08S01", "Connection interrupted during frame transfer.", 8006);
        }
    }
public:
    TcpTransport(const std::string& host, unsigned short port, unsigned timeout_seconds, TransportDeadline outer_deadline) {
        ignore_sigpipe();
        const auto deadline = (std::min)(outer_deadline, timeout_seconds ? Clock::now() + std::chrono::seconds(timeout_seconds) : TransportDeadline::max());
        addrinfo hints{};
        hints.ai_family = AF_UNSPEC;
        hints.ai_socktype = SOCK_STREAM;
        hints.ai_protocol = IPPROTO_TCP;
        addrinfo* addresses = nullptr;
        const auto service = std::to_string(port);
        const auto resolve = ::getaddrinfo(host.c_str(), service.c_str(), &hints, &addresses);
        if (resolve != 0) throw DriverError("08001", "Server address resolution failed.", resolve);
        std::unique_ptr<addrinfo, decltype(&freeaddrinfo)> guard(addresses, freeaddrinfo);
        int last_error = 0;
        for (auto address = addresses; address; address = address->ai_next) {
            if (deadline != TransportDeadline::max() && Clock::now() >= deadline)
                throw DriverError("HYT01", "Connection timeout expired.");
            const auto candidate = ::socket(address->ai_family, address->ai_socktype, address->ai_protocol);
            if (candidate < 0) { last_error = errno; continue; }
            const auto flags = ::fcntl(candidate, F_GETFL, 0);
            if (flags < 0 || ::fcntl(candidate, F_SETFL, flags | O_NONBLOCK) < 0) {
                last_error = errno; close_socket(candidate); continue;
            }
            bool connected = false;
            const auto rc = ::connect(candidate, address->ai_addr, address->ai_addrlen);
            if (rc == 0) connected = true;
            else if (errno == EINPROGRESS || errno == EWOULDBLOCK) {
                for (;;) {
                    if (deadline != TransportDeadline::max() && Clock::now() >= deadline) {
                        close_socket(candidate);
                        throw DriverError("HYT01", "Connection timeout expired.");
                    }
                    pollfd descriptor{candidate, POLLOUT, 0};
                    const auto selected = ::poll(&descriptor, 1, remaining_ms(deadline) < 0 ? 100 : remaining_ms(deadline));
                    if (selected < 0) {
                        if (errno == EINTR) continue;
                        last_error = errno;
            break;
                    }
                    if (selected > 0) {
                        int socket_error = 0;
                        socklen_t length = sizeof(socket_error);
                        if (::getsockopt(candidate, SOL_SOCKET, SO_ERROR, &socket_error, &length)) socket_error = errno;
                        connected = socket_error == 0;
                        last_error = socket_error;
                        break;
                    }
                }
            } else last_error = errno;
            if (connected) { socket_ = candidate;
            break; }
            close_socket(candidate);
        }
        if (socket_ < 0) throw DriverError("08001", "Could not connect to the server.", last_error);
        const int enabled = 1;
        ::setsockopt(socket_, IPPROTO_TCP, TCP_NODELAY, &enabled, sizeof(enabled));
        ::setsockopt(socket_, SOL_SOCKET, SO_KEEPALIVE, &enabled, sizeof(enabled));
    }
    ~TcpTransport() override { abort(); close_socket(socket_); }
    void send(std::string_view body, TransportDeadline deadline) override {
        if (body.empty() || body.size() > 16777216) throw DriverError("54000", "Protocol message size exceeds the limit.", 8003);
        const auto size = static_cast<std::uint32_t>(body.size());
        char header[4];
        for (unsigned i = 0; i < 4; ++i) header[i] = static_cast<char>(size >> ((3 - i) * 8));
        transfer(header, 4, true, deadline);
        transfer(const_cast<char*>(body.data()), body.size(), true, deadline);
    }
    std::string receive(std::size_t limit) override {
        unsigned char header[4]{};
        transfer(reinterpret_cast<char*>(header), 4, false);
        std::uint32_t size = 0;
        for (auto byte : header) size = (size << 8) | byte;
        if (!size || size > limit) throw DriverError("08S01", "Invalid frame length.", 8000);
        std::string body(size, 0);
        transfer(body.data(), size, false);
        return body;
    }
    void abort() noexcept override {
        if (!stopped_.exchange(true) && socket_ >= 0) ::shutdown(socket_, SHUT_RDWR);
    }
};
} // namespace
std::unique_ptr<Transport> tcp_transport(const std::string& host, unsigned short port, unsigned timeout_seconds, TransportDeadline deadline) {
    return std::make_unique<TcpTransport>(host, port, timeout_seconds, deadline);
}
} // namespace hwdbodbc
