#pragma once
#include "hwdbodbc/text.hpp"
#include <nlohmann/json.hpp>
#include <atomic>
#include <condition_variable>
#include <chrono>
#include <cstdint>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace hwdbodbc {
/** 프로토콜 JSON 값 타입이다. */
using Json = nlohmann::json;
/** 전송 단계의 절대 제한 시각이다. max() 는 제한 없음이다. */
using TransportDeadline = std::chrono::steady_clock::time_point;
/** 엄격한 JSON 메시지를 해석한다. 중복 키·깊이·잘못된 UTF-8 은 08S01/22021 로 거부한다. */
Json parse_message(std::string_view body);
/** 서버 응답의 종류별 필수 필드와 값 범위를 검증한다. 위반은 08S01 이다. */
void validate_response(const Json& message);
/** JSON 객체의 문자열 필드를 읽는다. 없거나 타입이 다르면 08S01 이다. */
std::string string_field(const Json& object, const char* key);
/** JSON 객체의 안전 정수 필드를 읽는다. 범위 밖·부호·소수는 08S01 이다. */
std::uint64_t integer_field(const Json& object, const char* key, std::uint64_t maximum = 9007199254740991ULL);

/** 메시지 하나를 TCP/TLS/UDP 위에서 보내고 받는 전송 인터페이스이다. */
class Transport {
public:
    virtual ~Transport() = default;
    virtual void send(std::string_view body, TransportDeadline deadline = TransportDeadline::max()) = 0;
    virtual std::string receive(std::size_t limit) = 0;
    virtual void abort() noexcept = 0;
    // UDP 전송은 helloOk 의 서버 조각 크기와 세션 시간 제한을 받는다.
    virtual bool is_udp() const noexcept { return false; }
    virtual void set_server_udp_options(unsigned, unsigned) {}
};
/** 호스트와 포트로 TCP(평문) 전송을 연다. connection/login 제한 시간을 누적 적용한다. */
std::unique_ptr<Transport> tcp_transport(const std::string& host, unsigned short port, unsigned timeout_seconds,
    TransportDeadline deadline = TransportDeadline::max());

// TLS(OpenSSL 3) 접속 설정이다. 검증은 기본으로 켠다.
/** OpenSSL TLS 접속 설정이다. verify 기본 true, CA 파일과 최소 TLS 버전을 지정한다. */
struct TlsOptions {
    bool verify = true;
    // 비어 있으면 운영체제 기본 CA 저장소를 신뢰한다. 값이 있으면 그 PEM 파일의 인증서만 루트로 신뢰한다.
    std::string caFile;
    std::string serverName;
    std::string minVersion = "TLSv1.2";
};
/** TLS 전송을 연다. 인증서 오류만 100ms 간격으로 최대 3회 시도한다. */
std::unique_ptr<Transport> tls_transport(const std::string& host, unsigned short port, unsigned timeout_seconds,
    TransportDeadline deadline, TlsOptions options);
// PEM 파일에 유효한 인증서가 하나 이상 있는지 확인한다. 문제가 있으면 HY024이다.
/** PEM CA 파일을 읽어 DER 인증서 목록으로 검증한다. 문제가 있으면 HY024 이다. */
std::vector<std::vector<std::uint8_t>> tls_load_pem_certificates(const std::string& path);
// UDP 신뢰성 계층 전송이다. UDP 구간은 암호화하지 않는다.
/** UDP 신뢰성 계층 전송을 연다. helloOk 후 서버 maxPacketSize 와 세션 유지 설정을 받는다. */
std::unique_ptr<Transport> udp_transport(const std::string& host, unsigned short port, unsigned timeout_seconds,
    TransportDeadline deadline);

/** SCRAM-SHA-256 클라이언트 계산기이다. nonce 생성, server-first 검증, proof 생성과 서버 서명 검증을 한다. */
class Scram {
    std::string nonce_;
    std::string first_;
    std::string signature_;
public:
    explicit Scram(const std::string& user);
    ~Scram();
    Scram(const Scram&) = delete;
    Scram& operator=(const Scram&) = delete;
    std::string first() const { return "n,," + first_; }
    std::string challenge(const std::string& server_first, std::string_view password);
    void verify(const std::string& final) const;
};

class Session;
struct OperationControl;
// 실행 mutex와 분리하여 취소 스레드가 요청 ID와 수명만 공유한다.
/** 실행 요청과 SQLCancel 스레드가 공유하는 ID·취소 상태이다. */
struct RequestControl {
    std::shared_ptr<Session> session;
    std::shared_ptr<OperationControl> operation;
    std::atomic<std::uint64_t> id{0};
    std::atomic<bool> cancel_requested{false}, cancel_sent{false};
    std::atomic<bool> completed{false}, finished{false};
};
/** 인증된 서버 세션이다. 수신 스레드로 응답을 id 별로 나눠 요청 시간 제한·취소·UDP ping 을 처리한다. */
class Session {
    std::unique_ptr<Transport> transport_;
    std::thread reader_;
    std::thread keepalive_;
    std::timed_mutex send_mutex_;
    std::mutex pending_mutex_;
    std::mutex authentication_mutex_;
    std::condition_variable authentication_condition_;
    std::atomic<std::int64_t> last_activity_ms_{0};
    std::atomic<unsigned> keepalive_interval_ms_{0};
    struct Pending { std::shared_ptr<std::promise<Json>> response; std::shared_ptr<RequestControl> control; };
    std::map<std::uint64_t, Pending> pending_;
    std::uint64_t next_id_ = 1;
    std::atomic<bool> dead_{false};
    std::atomic<bool> authenticated_{false};
    std::exception_ptr failure_;
    void read_loop() noexcept;
    void keepalive_loop() noexcept;
    void fail(std::exception_ptr error) noexcept;
    void touch() noexcept;
public:
    Json information;
    std::set<std::string> capabilities;
    explicit Session(std::unique_ptr<Transport> transport);
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;
    bool dead() const noexcept { return dead_; }
    Json request(Json message, const std::string& expected, unsigned timeout_seconds = 0,
        const std::shared_ptr<RequestControl>& control = {}, unsigned query_timeout_seconds = 0,
        TransportDeadline outer_deadline = TransportDeadline::max());
    void cancel(const std::shared_ptr<RequestControl>& control);
    void login(const std::string& user, std::string_view password, const std::string& tablespace = {},
        const std::string& time_zone = {}, unsigned timeout_seconds = 0, TransportDeadline deadline = TransportDeadline::max());
    void close();
    void abort() noexcept;
};
} // namespace hwdbodbc
