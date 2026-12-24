// UDP 신뢰성 계층(헤더·ACK·재전송·조각화·순서 보장·재조립) 전송 구현이다.
// UDP 신뢰성 계층 전송이다. (protocol.md 2-4절)
//
// - 20바이트 빅엔디언 헤더, SYN/ACK/DATA/FIN/RST, 조각·재조립, 즉시 ACK·누적 ACK·
//   중복 제거·순서 보장, 한 메시지 32조각 창, RFC 6298 RTO·Karn·backoff·재전송 한도.
// - I/O 스레드 하나가 수신 패킷, 재전송, 송신 창을 관리한다.
#include "hwdbodbc/protocol.hpp"
#include <arpa/inet.h>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstring>
#include <deque>
#include <fcntl.h>
#include <mutex>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace hwdbodbc {
namespace {
using Clock = std::chrono::steady_clock;

// UDP 패킷 헤더 상수이다. 매직/버전/플래그/창/재전송 한도/메시지 한도는 protocol.md 2-4 절과 같다.
constexpr std::uint16_t UDP_MAGIC = 0x4857;
constexpr unsigned char UDP_VERSION = 1;
constexpr unsigned char FLAG_SYN = 0x01, FLAG_ACK = 0x02, FLAG_DATA = 0x04, FLAG_FIN = 0x08, FLAG_RST = 0x10;
constexpr unsigned char KNOWN_FLAGS = FLAG_SYN | FLAG_ACK | FLAG_DATA | FLAG_FIN | FLAG_RST;
constexpr std::size_t HEADER_BYTES = 20;
constexpr std::size_t WINDOW_FRAGMENTS = 32;
constexpr int MAX_RETRANSMITS = 10;
constexpr std::size_t MAX_MESSAGE_BYTES = 16U * 1024U * 1024U;

/** 와이어 패킷 하나를 해석한 값과 페이로드이다. */
struct Packet {
    unsigned char flags = 0;
    std::uint32_t sessionId = 0;
    std::uint32_t seq = 0;
    std::uint16_t fragIndex = 0;
    std::uint16_t fragCount = 0;
    std::uint32_t ackSeq = 0;
    std::string payload;
};

std::uint16_t read16(const unsigned char* p) { return static_cast<std::uint16_t>((p[0] << 8) | p[1]); }
std::uint32_t read32(const unsigned char* p) {
    return (static_cast<std::uint32_t>(p[0]) << 24) | (static_cast<std::uint32_t>(p[1]) << 16)
        | (static_cast<std::uint32_t>(p[2]) << 8) | p[3];
}
void write16(std::string& out, std::uint16_t v) { out.push_back(static_cast<char>(v >> 8)); out.push_back(static_cast<char>(v & 0xff)); }
void write32(std::string& out, std::uint32_t v) {
    out.push_back(static_cast<char>((v >> 24) & 0xff)); out.push_back(static_cast<char>((v >> 16) & 0xff));
    out.push_back(static_cast<char>((v >> 8) & 0xff)); out.push_back(static_cast<char>(v & 0xff));
}
std::string encode_packet(const Packet& packet) {
    std::string out;
    out.reserve(HEADER_BYTES + packet.payload.size());
    write16(out, UDP_MAGIC);
    out.push_back(static_cast<char>(UDP_VERSION));
    out.push_back(static_cast<char>(packet.flags));
    write32(out, packet.sessionId);
    write32(out, packet.seq);
    write16(out, packet.fragIndex);
    write16(out, packet.fragCount);
    write32(out, packet.ackSeq);
    out.append(packet.payload);
    return out;
}
bool decode_packet(const unsigned char* bytes, std::size_t size, Packet& packet) {
    if (size < HEADER_BYTES) return false;
    if (read16(bytes) != UDP_MAGIC || bytes[2] != UDP_VERSION) return false;
    packet.flags = bytes[3];
    if ((packet.flags & ~KNOWN_FLAGS) != 0) return false;
    packet.sessionId = read32(bytes + 4);
    packet.seq = read32(bytes + 8);
    packet.fragIndex = read16(bytes + 12);
    packet.fragCount = read16(bytes + 14);
    packet.ackSeq = read32(bytes + 16);
    packet.payload.assign(reinterpret_cast<const char*>(bytes + HEADER_BYTES), size - HEADER_BYTES);
    if ((packet.flags & FLAG_DATA) != 0) {
        if (packet.fragCount < 1 || packet.fragIndex >= packet.fragCount || packet.payload.empty()) return false;
    } else if (!packet.payload.empty()) {
        return false;
    }
    return true;
}

/** 전송 중인 메시지의 조각 하나와 ACK·재전송 상태이다. */
struct OutFragment {
    std::string payload;
    bool sent = false;
    bool acked = false;
    Clock::time_point sentAt{};
    int retransmits = 0;
};
/** 신뢰성 계층이 한 번에 하나만 전송하는 메시지 상태이다. */
struct OutMessage {
    std::uint32_t seq = 0;
    std::vector<OutFragment> fragments;
    std::size_t nextToSend = 0;
    std::size_t inflight = 0;
    std::size_t unacked = 0;
    bool confirmed = false;
    bool done = false;
    double rtoMs = 300;
};

void ignore_sigpipe() {
    static std::once_flag once;
    std::call_once(once, [] { std::signal(SIGPIPE, SIG_IGN); });
}

/** UDP 소켓·재전송 타이머·조각 조립을 I/O 스레드 하나로 관리하는 전송 구현이다. */
class UdpTransport final : public Transport {
    int fd_ = -1;
    int wake_[2] = {-1, -1};
    std::thread io_;
    std::recursive_mutex mutex_;
    std::condition_variable_any cv_;
    std::atomic<bool> stopped_{false};
    std::exception_ptr failure_;
    std::uint32_t sessionId_ = 0;
    std::size_t maxPacketSize_ = 1200;
    std::uint32_t nextSeq_ = 1;
    bool heardFromServer_ = false;

    std::deque<std::shared_ptr<OutMessage>> outgoing_;
    std::shared_ptr<OutMessage> current_;

    double srtt_ = -1;
    double rttvar_ = 0;
    double rto_ = 300;

    std::uint32_t expectedSeq_ = 1;
    std::uint32_t assemblySeq_ = 0;
    std::uint16_t assemblyCount_ = 0;
    std::vector<std::string> assemblyParts_;
    std::vector<bool> assemblyHave_;
    std::size_t assemblyReceived_ = 0;
    std::size_t assemblyBytes_ = 0;
    std::deque<std::string> incoming_;

    void wake() noexcept {
        if (wake_[1] >= 0) { const char byte = 1; const auto rc = ::write(wake_[1], &byte, 1); (void)rc; }
    }
    void fail(const char* state, const std::string& message, SQLINTEGER native = 8006) {
        if (stopped_.load()) return;
        {
            std::lock_guard<std::recursive_mutex> lock(mutex_);
            if (!failure_) {
                try { throw DriverError(state, message, native); }
                catch (...) { failure_ = std::current_exception(); }
            }
        }
        stopped_ = true;
        cv_.notify_all();
        wake();
    }
    void throw_if_failed() {
        if (!failure_) return;
        auto failure = failure_;
        std::rethrow_exception(failure);
    }
    void send_raw(const std::string& bytes) {
        const auto rc = ::send(fd_, bytes.data(), bytes.size(), 0);
        if (rc < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) return;
            if (errno == ECONNREFUSED) { fail("08006", "Cannot reach the UDP server: nothing is listening on that port."); return; }
            fail("08006", "UDP send failed.", errno);
        }
    }
    std::uint32_t delivered_seq() const { return expectedSeq_ - 1; }
    void send_ack(const Packet& packet) {
        Packet ack;
        ack.flags = static_cast<unsigned char>(FLAG_ACK | (packet.flags & FLAG_SYN));
        ack.sessionId = sessionId_;
        ack.seq = packet.seq;
        ack.fragIndex = packet.fragIndex;
        ack.fragCount = 0;
        ack.ackSeq = delivered_seq();
        send_raw(encode_packet(ack));
    }
    void sample_rtt(double sampleMs) {
        if (sampleMs < 0) sampleMs = 0;
        if (srtt_ < 0) { srtt_ = sampleMs; rttvar_ = sampleMs / 2; }
        else { rttvar_ = 0.75 * rttvar_ + 0.25 * std::abs(srtt_ - sampleMs); srtt_ = 0.875 * srtt_ + 0.125 * sampleMs; }
        rto_ = std::min(3000.0, std::max(50.0, srtt_ + std::max(1.0, 4 * rttvar_)));
    }
    void finish_current() {
        if (current_) current_->done = true;
        current_.reset();
        cv_.notify_all();
    }
    void on_ack(const Packet& packet) {
        if (!current_ || current_->seq != packet.seq || packet.fragIndex >= current_->fragments.size()) return;
        auto& fragment = current_->fragments[packet.fragIndex];
        if (!fragment.sent || fragment.acked) return;
        fragment.acked = true;
        current_->confirmed = true;
        if (current_->inflight) --current_->inflight;
        if (current_->unacked) --current_->unacked;
        if (fragment.retransmits == 0) {
            const auto sample = std::chrono::duration<double, std::milli>(Clock::now() - fragment.sentAt).count();
            sample_rtt(sample);
        }
        if (current_->unacked == 0) finish_current();
        else send_window();
    }
    void on_data(const Packet& packet) {
        if (packet.seq < expectedSeq_) { send_ack(packet); return; }
        if (packet.seq > expectedSeq_) return;
        if (assemblySeq_ == 0) {
            assemblySeq_ = packet.seq;
            assemblyCount_ = packet.fragCount;
            assemblyParts_.assign(packet.fragCount, {});
            assemblyHave_.assign(packet.fragCount, false);
            assemblyReceived_ = 0;
            assemblyBytes_ = 0;
        } else if (assemblyCount_ != packet.fragCount) {
            fail("08S01", "The fragment count of a UDP message changed.", 8006);
            return;
        }
        if (assemblyHave_[packet.fragIndex]) { send_ack(packet); return; }
        if (assemblyBytes_ + packet.payload.size() > MAX_MESSAGE_BYTES) {
            fail("08S01", "UDP message exceeds the allowed size.", 8000);
            return;
        }
        assemblyParts_[packet.fragIndex] = packet.payload;
        assemblyHave_[packet.fragIndex] = true;
        ++assemblyReceived_;
        assemblyBytes_ += packet.payload.size();
        if (assemblyReceived_ < assemblyCount_) { send_ack(packet); return; }
        std::string body;
        body.reserve(assemblyBytes_);
        for (const auto& part : assemblyParts_) body += part;
        assemblyParts_.clear();
        assemblyHave_.clear();
        assemblySeq_ = 0;
        ++expectedSeq_;
        send_ack(packet);
        incoming_.push_back(std::move(body));
        cv_.notify_all();
    }
    void process_packet(const unsigned char* bytes, std::size_t size) {
        Packet packet;
        if (!decode_packet(bytes, size, packet)) return;
        if (sessionId_ == 0) {
            if (packet.sessionId == 0) return;
            sessionId_ = packet.sessionId;
        } else if (packet.sessionId != sessionId_) {
            return;
        }
        heardFromServer_ = true;
        if ((packet.flags & FLAG_RST) != 0) { fail("08006", "The server does not know this UDP session; it may have timed out."); return; }
        if ((packet.flags & FLAG_FIN) != 0) { fail("08006", "The server closed the UDP session."); return; }
        if ((packet.flags & FLAG_ACK) != 0 && (packet.flags & FLAG_DATA) == 0) on_ack(packet);
        if (current_ && packet.ackSeq >= current_->seq) { current_->confirmed = true; finish_current(); }
        if ((packet.flags & FLAG_DATA) != 0) on_data(packet);
    }
    void send_window() {
        if (!current_) {
            if (outgoing_.empty()) return;
            current_ = outgoing_.front();
            outgoing_.pop_front();
        }
        auto& message = *current_;
        const double now_ms = std::chrono::duration<double, std::milli>(Clock::now().time_since_epoch()).count();
        (void)now_ms;
        while (message.nextToSend < message.fragments.size() && message.inflight < WINDOW_FRAGMENTS) {
            auto& fragment = message.fragments[message.nextToSend];
            Packet packet;
            packet.flags = static_cast<unsigned char>(FLAG_DATA | (message.seq == 1 ? FLAG_SYN : 0));
            packet.sessionId = sessionId_;
            packet.seq = message.seq;
            packet.fragIndex = static_cast<std::uint16_t>(message.nextToSend);
            packet.fragCount = static_cast<std::uint16_t>(message.fragments.size());
            packet.ackSeq = delivered_seq();
            packet.payload = fragment.payload;
            send_raw(encode_packet(packet));
            fragment.sent = true;
            fragment.sentAt = Clock::now();
            message.inflight++;
            message.nextToSend++;
        }
    }
    void retransmit_if_due() {
        if (!current_) return;
        const auto now = Clock::now();
        for (auto& fragment : current_->fragments) {
            if (!fragment.sent || fragment.acked) continue;
            const auto elapsed = std::chrono::duration<double, std::milli>(now - fragment.sentAt).count();
            if (elapsed < current_->rtoMs) continue;
            if (fragment.retransmits >= MAX_RETRANSMITS) {
                fail("08006", "The server did not respond (UDP retransmissions exhausted).");
                return;
            }
            // 같은 조각을 재전송할 때마다 RTO 를 2배로 늘린다. (상한 3초)
            current_->rtoMs = std::min(3000.0, current_->rtoMs * 2);
            Packet packet;
            packet.flags = static_cast<unsigned char>(FLAG_DATA | (current_->seq == 1 ? FLAG_SYN : 0));
            packet.sessionId = sessionId_;
            packet.seq = current_->seq;
            const auto index = static_cast<std::size_t>(&fragment - current_->fragments.data());
            packet.fragIndex = static_cast<std::uint16_t>(index);
            packet.fragCount = static_cast<std::uint16_t>(current_->fragments.size());
            packet.ackSeq = delivered_seq();
            packet.payload = fragment.payload;
            send_raw(encode_packet(packet));
            fragment.sentAt = Clock::now();
            fragment.retransmits++;
        }
    }
    int next_timeout_ms() {
        int timeout = 100;
        if (current_) {
            const auto now = Clock::now();
            for (const auto& fragment : current_->fragments) {
                if (!fragment.sent || fragment.acked) continue;
                const auto remaining = current_->rtoMs - std::chrono::duration<double, std::milli>(now - fragment.sentAt).count();
                const auto value = remaining <= 0 ? 0 : static_cast<int>(remaining) + 1;
                if (value < timeout) timeout = value;
            }
        }
        return timeout;
    }
    void io_loop() noexcept {
        try {
            std::vector<unsigned char> buffer(65536);
            while (!stopped_.load()) {
                {
                    std::lock_guard<std::recursive_mutex> lock(mutex_);
                    if (!stopped_.load() && !current_) send_window();
                    retransmit_if_due();
                }
                if (stopped_.load()) break;
                pollfd descriptors[2]{{fd_, POLLIN, 0}, {wake_[0], POLLIN, 0}};
                const auto rc = ::poll(descriptors, 2, next_timeout_ms());
                if (rc < 0) { if (errno == EINTR) continue; fail("08006", "UDP socket polling failed.", errno);
            break; }
                if (descriptors[1].revents & POLLIN) {
                    char drain[64]; while (::read(wake_[0], drain, sizeof(drain)) > 0) {}
                }
                if (descriptors[0].revents & POLLIN) {
                    for (;;) {
                        const auto count = ::recv(fd_, buffer.data(), buffer.size(), MSG_DONTWAIT);
                        if (count > 0) {
                            std::lock_guard<std::recursive_mutex> lock(mutex_);
                            process_packet(buffer.data(), static_cast<std::size_t>(count));
                            if (stopped_.load()) break;
                            continue;
                        }
                        if (count < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;
                        if (count < 0 && errno == EINTR) continue;
                        if (count < 0 && errno == ECONNREFUSED && !heardFromServer_) {
                            fail("08006", "Cannot reach the UDP server: nothing is listening on that port.");
                        } else if (count < 0) {
                            fail("08006", "UDP receive failed.", errno);
                        }
                        break;
                    }
                } else if (descriptors[0].revents & (POLLERR | POLLHUP | POLLNVAL)) {
                    int socket_error = 0; socklen_t length = sizeof(socket_error);
                    ::getsockopt(fd_, SOL_SOCKET, SO_ERROR, &socket_error, &length);
                    if (socket_error == ECONNREFUSED && !heardFromServer_)
                        fail("08006", "Cannot reach the UDP server: nothing is listening on that port.");
                    else if (!stopped_.load())
                        fail("08006", "UDP socket error.", socket_error);
                }
            }
        } catch (...) {
            std::lock_guard<std::recursive_mutex> lock(mutex_);
            if (!failure_) failure_ = std::current_exception();
            stopped_ = true;
            cv_.notify_all();
        }
    }

public:
    UdpTransport(const std::string& host, unsigned short port, unsigned timeout_seconds, TransportDeadline outer_deadline) {
        ignore_sigpipe();
        const auto deadline = (std::min)(outer_deadline, timeout_seconds ? Clock::now() + std::chrono::seconds(timeout_seconds) : TransportDeadline::max());
        addrinfo hints{};
        hints.ai_family = AF_UNSPEC;
        hints.ai_socktype = SOCK_DGRAM;
        hints.ai_protocol = IPPROTO_UDP;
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
                last_error = errno; ::close(candidate); continue;
            }
            if (::connect(candidate, address->ai_addr, address->ai_addrlen) == 0) { fd_ = candidate;
            break; }
            last_error = errno; ::close(candidate);
        }
        if (fd_ < 0) throw DriverError("08001", "Could not open a UDP connection to the server.", last_error);
        if (::pipe(wake_) != 0) {
            const auto error = errno; ::close(fd_); fd_ = -1;
            throw DriverError("08001", "Could not create the UDP wake pipe.", error);
        }
        ::fcntl(wake_[0], F_SETFL, O_NONBLOCK);
        ::fcntl(wake_[1], F_SETFL, O_NONBLOCK);
        io_ = std::thread([this] { io_loop(); });
    }
    ~UdpTransport() override {
        abort();
        if (io_.joinable()) io_.join();
        if (fd_ >= 0) ::close(fd_);
        if (wake_[0] >= 0) ::close(wake_[0]);
        if (wake_[1] >= 0) ::close(wake_[1]);
    }
    bool is_udp() const noexcept override { return true; }
    void set_server_udp_options(unsigned max_packet_size, unsigned) override {
        if (max_packet_size >= 64 && max_packet_size <= 65507) {
            std::lock_guard<std::recursive_mutex> lock(mutex_);
            maxPacketSize_ = std::min<std::size_t>(1200, max_packet_size);
        }
        wake();
    }
    void send(std::string_view body, TransportDeadline deadline) override {
        if (body.empty() || body.size() > MAX_MESSAGE_BYTES)
            throw DriverError("54000", "Protocol message size exceeds the limit.", 8003);
        std::shared_ptr<OutMessage> message = std::make_shared<OutMessage>();
        {
            std::lock_guard<std::recursive_mutex> lock(mutex_);
            throw_if_failed();
            if (stopped_.load()) throw DriverError("08S01", "Connection was closed.", 8006);
            const auto payload_limit = maxPacketSize_ > HEADER_BYTES ? maxPacketSize_ - HEADER_BYTES : 1;
            const auto fragments = (body.size() + payload_limit - 1) / payload_limit;
            if (fragments > 65535) throw DriverError("54000", "The message needs too many UDP fragments.", 8003);
            message->seq = nextSeq_++;
            message->fragments.resize(fragments);
            message->unacked = fragments;
            for (std::size_t i = 0; i < fragments; ++i) {
                const auto start = i * payload_limit;
                message->fragments[i].payload = std::string(body.substr(start, std::min(payload_limit, body.size() - start)));
            }
            outgoing_.push_back(message);
        }
        wake();
        std::unique_lock<std::recursive_mutex> lock(mutex_);
        const auto ready = [&] { throw_if_failed(); return message->done; };
        if (deadline == TransportDeadline::max()) {
            cv_.wait(lock, ready);
        } else if (!cv_.wait_until(lock, deadline, ready)) {
            throw DriverError("HYT01", "Socket transfer timeout expired.");
        }
        throw_if_failed();
        if (stopped_.load()) throw DriverError("08S01", "Connection was closed.", 8006);
    }
    std::string receive(std::size_t limit) override {
        std::unique_lock<std::recursive_mutex> lock(mutex_);
        for (;;) {
            if (!incoming_.empty()) {
                auto body = std::move(incoming_.front());
                incoming_.pop_front();
                if (body.empty() || body.size() > limit) throw DriverError("08S01", "Invalid frame length.", 8000);
                return body;
            }
            throw_if_failed();
            if (stopped_.load()) throw DriverError("08S01", "Connection was closed.", 8006);
            cv_.wait(lock);
        }
    }
    void abort() noexcept override {
        if (stopped_.exchange(true)) return;
        std::uint32_t session = 0;
        {
            std::lock_guard<std::recursive_mutex> lock(mutex_);
            session = sessionId_;
        }
        if (session != 0 && fd_ >= 0) {
            Packet fin;
            fin.flags = FLAG_FIN;
            fin.sessionId = session;
            fin.seq = 0; fin.fragIndex = 0; fin.fragCount = 0;
            fin.ackSeq = expectedSeq_ - 1;
            const auto bytes = encode_packet(fin);
            const auto rc1 = ::send(fd_, bytes.data(), bytes.size(), 0); (void)rc1;
            const auto rc2 = ::send(fd_, bytes.data(), bytes.size(), 0); (void)rc2;
        }
        cv_.notify_all();
        wake();
    }
};
} // namespace

std::unique_ptr<Transport> udp_transport(const std::string& host, unsigned short port, unsigned timeout_seconds,
    TransportDeadline deadline) {
    return std::make_unique<UdpTransport>(host, port, timeout_seconds, deadline);
}
} // namespace hwdbodbc
