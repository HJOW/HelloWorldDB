// OpenSSL 3 TLS 전송, 인증서 검증, 100ms 재시도 3회, 최소 TLS 버전 설정 구현이다.
// OpenSSL 3 TLS 전송이다. TCP 소켓 위에 TLS를 얹어 공통 Transport로 제공한다.
//
// - 핸드셰이크는 논블로킹 소켓과 poll 로 수행하고 DNS·연결·핸드셰이크에 로그인 제한 시간을 누적 적용한다.
// - 인증서 검증은 기본으로 켠다. SSLCA 가 있으면 그 PEM 파일을 루트로만 신뢰하고, 없으면 시스템 기본 CA 를 쓴다.
// - 검증 끄기는 명시 옵션에서만 허용한다.
// - 인증서 오류에만 100 ms 뒤 새 연결로 최대 2회 다시 시도한다(연결 시도 최대 3번). 그 밖의 실패는 바로 실패한다.
#include "hwdbodbc/protocol.hpp"
#include <arpa/inet.h>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <mutex>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <openssl/err.h>
#include <openssl/pem.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>
#include <poll.h>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace hwdbodbc {
namespace {
using Clock = std::chrono::steady_clock;

struct TlsCertFailure {
    std::string cause;
    std::string detail;
};

void ignore_sigpipe() {
    static std::once_flag once;
    std::call_once(once, [] { std::signal(SIGPIPE, SIG_IGN); });
}

void close_socket(int fd) noexcept { if (fd >= 0) ::close(fd); }

int remaining_ms(TransportDeadline deadline) {
    if (deadline == TransportDeadline::max()) return -1;
    const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count();
    return remaining <= 0 ? 0 : static_cast<int>(remaining);
}

bool wait_fd(int fd, bool write, TransportDeadline deadline, const std::atomic<bool>& stopped) {
    for (;;) {
        if (stopped.load()) throw DriverError("08S01", "Connection was closed.", 8006);
        if (deadline != TransportDeadline::max() && Clock::now() >= deadline)
            throw DriverError("HYT01", "Socket transfer timeout expired.");
        pollfd descriptor{fd, static_cast<short>(write ? POLLOUT : POLLIN), 0};
        const auto wait = remaining_ms(deadline) < 0 ? 100 : remaining_ms(deadline);
        const auto rc = ::poll(&descriptor, 1, wait);
        if (rc > 0) {
            if (descriptor.revents & (POLLERR | POLLHUP | POLLNVAL))
                throw DriverError("08S01", "Connection interrupted during transfer.", 8006);
            return true;
        }
        if (rc < 0 && errno != EINTR) throw DriverError("08S01", "Socket polling failed.", errno);
    }
}

struct SslContext {
    SSL_CTX* value = nullptr;
    SslContext() = default;
    ~SslContext() { if (value) SSL_CTX_free(value); }
    SslContext(const SslContext&) = delete;
    SslContext& operator=(const SslContext&) = delete;
};

struct SslHandle {
    SSL* value = nullptr;
    SslHandle() = default;
    ~SslHandle() { if (value) SSL_free(value); }
    SSL* release() { SSL* released = value; value = nullptr; return released; }
    SslHandle(const SslHandle&) = delete;
    SslHandle& operator=(const SslHandle&) = delete;
};

struct FdGuard {
    int value = -1;
    ~FdGuard() { close_socket(value); }
    FdGuard(const FdGuard&) = delete;
    FdGuard& operator=(const FdGuard&) = delete;
    int release() { const int fd = value; value = -1; return fd; }
};

std::string cert_cause(int code) {
    switch (code) {
    case X509_V_ERR_CERT_HAS_EXPIRED: return "CERT_HAS_EXPIRED";
    case X509_V_ERR_CERT_NOT_YET_VALID: return "CERT_NOT_YET_VALID";
    case X509_V_ERR_DEPTH_ZERO_SELF_SIGNED_CERT: return "DEPTH_ZERO_SELF_SIGNED_CERT";
    case X509_V_ERR_SELF_SIGNED_CERT_IN_CHAIN: return "SELF_SIGNED_CERT_IN_CHAIN";
    case X509_V_ERR_UNABLE_TO_VERIFY_LEAF_SIGNATURE: return "UNABLE_TO_VERIFY_LEAF_SIGNATURE";
    case X509_V_ERR_UNABLE_TO_GET_ISSUER_CERT: return "UNABLE_TO_GET_ISSUER_CERT";
    case X509_V_ERR_UNABLE_TO_GET_ISSUER_CERT_LOCALLY: return "UNABLE_TO_GET_ISSUER_CERT_LOCALLY";
    case X509_V_ERR_CERT_UNTRUSTED: return "CERT_UNTRUSTED";
    case X509_V_ERR_CERT_REVOKED: return "CERT_REVOKED";
    case X509_V_ERR_HOSTNAME_MISMATCH:
    case X509_V_ERR_IP_ADDRESS_MISMATCH: return "ERR_TLS_CERT_ALTNAME_INVALID";
    default: return "CERT_UNTRUSTED";
    }
}

// tcp.cpp와 같은 제한 시간 규칙이다. DNS·연결에 outer_deadline을 누적 적용한다.
int tcp_connect(const std::string& host, unsigned short port, unsigned timeout_seconds,
    TransportDeadline outer_deadline, const std::atomic<bool>& stopped) {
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
        if (stopped.load()) throw DriverError("08S01", "Connection was closed.", 8006);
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
                if (stopped.load()) { close_socket(candidate); throw DriverError("08S01", "Connection was closed.", 8006); }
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
        if (connected) {
            const int enabled = 1;
            ::setsockopt(candidate, IPPROTO_TCP, TCP_NODELAY, &enabled, sizeof(enabled));
            ::setsockopt(candidate, SOL_SOCKET, SO_KEEPALIVE, &enabled, sizeof(enabled));
            return candidate;
        }
        close_socket(candidate);
    }
    throw DriverError("08001", "Could not connect to the server.", last_error);
}

class TlsTransport final : public Transport {
    int socket_ = -1;
    SslHandle ssl_;
    // OpenSSL 의 SSL 객체는 한 스레드가 읽고 다른 스레드가 동시에 쓸 때 잠금이 필요하다.
    std::mutex ssl_mutex_;
    std::atomic<bool> stopped_{false};
    std::string decrypted_;
    std::string plaintext_send_;

    std::string complete(std::size_t limit) {
        if (decrypted_.size() < 4) return {};
        std::uint32_t size = 0;
        for (int i = 0; i < 4; ++i) size = (size << 8) | static_cast<unsigned char>(decrypted_[static_cast<std::size_t>(i)]);
        if (!size || size > limit) throw DriverError("08S01", "Invalid frame length.", 8000);
        if (decrypted_.size() < 4 + size) return {};
        std::string body = decrypted_.substr(4, size);
        decrypted_.erase(0, 4 + size);
        return body;
    }

public:
    TlsTransport(int socket, SSL* ssl) : socket_(socket), ssl_{ssl} {}
    ~TlsTransport() override {
        abort();
        close_socket(socket_);
    }
    void send(std::string_view body, TransportDeadline deadline) override {
        if (body.empty() || body.size() > 16777216) throw DriverError("54000", "Protocol message size exceeds the limit.", 8003);
        const auto size = static_cast<std::uint32_t>(body.size());
        plaintext_send_.resize(4 + body.size());
        for (unsigned i = 0; i < 4; ++i) plaintext_send_[i] = static_cast<char>(size >> ((3 - i) * 8));
        std::memcpy(plaintext_send_.data() + 4, body.data(), body.size());
        std::size_t offset = 0;
        while (offset < plaintext_send_.size()) {
            const auto chunk = static_cast<int>((std::min)(plaintext_send_.size() - offset, static_cast<std::size_t>(INT32_MAX)));
            int rc = 0;
            int error = SSL_ERROR_NONE;
            {
                std::lock_guard<std::mutex> lock(ssl_mutex_);
                rc = SSL_write(ssl_.value, plaintext_send_.data() + offset, chunk);
                if (rc <= 0) error = SSL_get_error(ssl_.value, rc);
            }
            if (rc > 0) { offset += static_cast<std::size_t>(rc); continue; }
            if (error == SSL_ERROR_WANT_READ) { wait_fd(socket_, false, deadline, stopped_); continue; }
            if (error == SSL_ERROR_WANT_WRITE) { wait_fd(socket_, true, deadline, stopped_); continue; }
            throw DriverError("08S01", "Connection interrupted during TLS transfer.", 8006);
        }
    }
    std::string receive(std::size_t limit) override {
        for (;;) {
            if (auto body = complete(limit); !body.empty()) return body;
            char chunk[16384];
            int count = 0;
            int error = SSL_ERROR_NONE;
            {
                std::lock_guard<std::mutex> lock(ssl_mutex_);
                count = SSL_read(ssl_.value, chunk, sizeof(chunk));
                if (count <= 0) error = SSL_get_error(ssl_.value, count);
            }
            if (count > 0) {
                decrypted_.append(chunk, static_cast<std::size_t>(count));
                continue;
            }
            if (error == SSL_ERROR_WANT_READ) { wait_fd(socket_, false, TransportDeadline::max(), stopped_); continue; }
            if (error == SSL_ERROR_WANT_WRITE) { wait_fd(socket_, true, TransportDeadline::max(), stopped_); continue; }
            if (error == SSL_ERROR_ZERO_RETURN) {
                if (auto body = complete(limit); !body.empty()) return body;
                throw DriverError("08S01", "Connection interrupted during frame transfer.", 8006);
            }
            if (error == SSL_ERROR_SYSCALL && errno == EINTR) continue;
            throw DriverError("08S01", "Connection interrupted during frame transfer.", 8006);
        }
    }
    void abort() noexcept override {
        if (!stopped_.exchange(true) && socket_ >= 0) ::shutdown(socket_, SHUT_RDWR);
    }
};
} // namespace

std::vector<std::vector<std::uint8_t>> tls_load_pem_certificates(const std::string& path) {
    if (path.empty()) throw DriverError("HY024", "Invalid CA certificate path.");
    FILE* file = std::fopen(path.c_str(), "rb");
    if (!file) throw DriverError("HY024", "Could not read the CA certificate file.");
    std::string text;
    char chunk[4096];
    std::size_t read = 0;
    while ((read = std::fread(chunk, 1, sizeof(chunk), file)) > 0) text.append(chunk, read);
    std::fclose(file);
    std::vector<std::vector<std::uint8_t>> certificates;
    BIO* bio = BIO_new_mem_buf(text.data(), static_cast<int>(text.size()));
    if (!bio) throw DriverError("HY024", "Invalid CA certificate file.");
    for (;;) {
        X509* certificate = PEM_read_bio_X509(bio, nullptr, nullptr, nullptr);
        if (!certificate) break;
        const auto length = i2d_X509(certificate, nullptr);
        if (length <= 0) { X509_free(certificate);
            break; }
        std::vector<std::uint8_t> der(static_cast<std::size_t>(length));
        unsigned char* pointer = der.data();
        i2d_X509(certificate, &pointer);
        X509_free(certificate);
        certificates.push_back(std::move(der));
    }
    BIO_free(bio);
    if (certificates.empty()) throw DriverError("HY024", "Invalid CA certificate file.");
    return certificates;
}

std::unique_ptr<Transport> tls_transport(const std::string& host, unsigned short port, unsigned timeout_seconds,
    TransportDeadline deadline, TlsOptions options) {
    ignore_sigpipe();
    if (options.serverName.empty()) options.serverName = host;
    std::string last_cause = "unknown error";
    std::string last_detail = "the TLS handshake failed";
    for (int attempt = 1; attempt <= 3; ++attempt) {
        try {
            std::atomic<bool> stopped{false};
            FdGuard fd{tcp_connect(host, port, timeout_seconds, deadline, stopped)};
            SslContext context;
            context.value = SSL_CTX_new(TLS_client_method());
            if (!context.value) throw DriverError("HY000", "Could not initialize TLS context.");
            SSL_CTX_set_options(context.value, SSL_OP_NO_COMPRESSION);
            int version = TLS1_2_VERSION;
            bool legacy = false;
            if (options.minVersion == "TLSv1") { version = TLS1_VERSION; legacy = true; }
            else if (options.minVersion == "TLSv1.1") { version = TLS1_1_VERSION; legacy = true; }
            else if (options.minVersion == "TLSv1.3") version = TLS1_3_VERSION;
            if (legacy) {
                // 낮은 TLS 버전만 허용한 서버에 접속할 때만 보안 수준을 낮추고 경고를 남긴다.
                SSL_CTX_set_security_level(context.value, 0);
                std::fprintf(stderr, "HelloWorldDB ODBC: warning: TLS minimum version lowered to %s (security level 0).\n", options.minVersion.c_str());
            }
            if (SSL_CTX_set_min_proto_version(context.value, version) != 1
                || SSL_CTX_set_max_proto_version(context.value, 0) != 1)
                throw DriverError("HY000", "Could not configure the TLS minimum version.");
            if (options.verify) {
                SSL_CTX_set_verify(context.value, SSL_VERIFY_PEER, nullptr);
                if (!options.caFile.empty()) {
                    if (SSL_CTX_load_verify_locations(context.value, options.caFile.c_str(), nullptr) != 1)
                        throw DriverError("HY024", "Could not load the CA certificate file.");
                } else {
                    SSL_CTX_set_default_verify_paths(context.value);
                }
            } else {
                SSL_CTX_set_verify(context.value, SSL_VERIFY_NONE, nullptr);
            }
            SslHandle ssl;
            ssl.value = SSL_new(context.value);
            if (!ssl.value) throw DriverError("HY000", "Could not initialize TLS connection.");
            SSL_set_fd(ssl.value, fd.value);
            const auto target = options.serverName.empty() ? host : options.serverName;
            in_addr v4{};
            in6_addr v6{};
            const bool is_ip = ::inet_pton(AF_INET, target.c_str(), &v4) == 1 || ::inet_pton(AF_INET6, target.c_str(), &v6) == 1;
            if (!is_ip && SSL_set_tlsext_host_name(ssl.value, target.c_str()) != 1)
                throw DriverError("08001", "Could not set TLS server name.", 8007);
            if (options.verify) {
                X509_VERIFY_PARAM* parameter = SSL_get0_param(ssl.value);
                X509_VERIFY_PARAM_set_hostflags(parameter, X509_CHECK_FLAG_NO_PARTIAL_WILDCARDS);
                if (is_ip) {
                    if (X509_VERIFY_PARAM_set1_ip_asc(parameter, target.c_str()) != 1)
                        throw DriverError("HY024", "Invalid server IP address for TLS verification.");
                } else if (X509_VERIFY_PARAM_set1_host(parameter, target.data(), target.size()) != 1) {
                    throw DriverError("08001", "Could not set TLS verification host.", 8007);
                }
            }
            for (;;) {
                const auto rc = SSL_connect(ssl.value);
                if (rc == 1) break;
                const auto error = SSL_get_error(ssl.value, rc);
                if (error == SSL_ERROR_WANT_READ) { wait_fd(fd.value, false, deadline, stopped); continue; }
                if (error == SSL_ERROR_WANT_WRITE) { wait_fd(fd.value, true, deadline, stopped); continue; }
                if (options.verify) {
                    const auto verify = SSL_get_verify_result(ssl.value);
                    if (verify != X509_V_OK) {
                        const auto cause = cert_cause(static_cast<int>(verify));
                        throw TlsCertFailure{cause, X509_verify_cert_error_string(verify)};
                    }
                }
                ERR_clear_error();
                throw DriverError("08001", "TLS handshake failed.", 8007);
            }
            if (options.verify) {
                const auto verify = SSL_get_verify_result(ssl.value);
                if (verify != X509_V_OK) throw TlsCertFailure{cert_cause(static_cast<int>(verify)), X509_verify_cert_error_string(verify)};
            }
            return std::make_unique<TlsTransport>(fd.release(), ssl.release());
        } catch (const TlsCertFailure& failure) {
            last_cause = failure.cause;
            last_detail = failure.detail;
            if (attempt >= 3)
                throw DriverError("08001",
                    "The server certificate could not be verified (" + last_cause + ") after 3 attempts: " + last_detail + ".", 8007);
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }
    throw DriverError("08001",
        "The server certificate could not be verified (" + last_cause + ") after 3 attempts: " + last_detail + ".", 8007);
}
} // namespace hwdbodbc
