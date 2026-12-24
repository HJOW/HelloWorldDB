# HelloWorldDB Unix ODBC

HelloWorldDB 에 접속하는 **Unix ODBC(unixODBC) 드라이버**이다. Linux 와 macOS 의 unixODBC Driver Manager 를 쓰는 C/C++ 프로그램, `isql`·`iusql`, ODBC 지원 도구가 대상이다.

- 상태: **UO-0 ~ UO-13 구현·검증 완료(다른 배포판·macOS·32비트 실제 실행은 이 호스트에서 미시험)**. `libhwdbodbc.so.0` 은 ODBC 3.8 Core 와 카탈로그·트랜잭션·descriptor·배열·실행 시 데이터·취소를 구현한다.
- Setup 라이브러리 `libhwdbodbcs.so.0` 은 `ConfigDSN`·`ConfigDriver` 를 제공한다.
- 사양의 최상위 기준은 [AGENTS.md](../AGENTS.md), 통신은 [서버 프로토콜](../rdbms/docs/protocol.md), 타입은 [서버 타입 정책](../rdbms/docs/data-types.md)을 따른다.
- 세부 진행·결정·검증 기록은 [PROGRESS.md](PROGRESS.md), [API 계약](docs/api-support.md), [검증 기록](docs/verification.md)에 있다.

## 빠른 시작

```sh
# 1) 의존성 준비 (root/sudo 가 없으면 프로젝트 안 .deps/ 에 unixODBC·OpenSSL 헤더·ICU·CMake 를 준비한다)
unixodbc/scripts/setup-deps.sh

# 2) 빌드와 시험 (dev, release, asan)
unixodbc/scripts/build-and-test.sh dev
```

`rdbms` 통합 시험은 `../rdbms` 가 빌드되어 있어야 한다.

```sh
(cd rdbms && npm install && npm run build)
```

이미 시스템에 CMake·unixODBC·OpenSSL 3 개발 헤더·ICU 개발 헤더가 있으면 `.deps` 없이도 빌드된다.

```sh
cd unixodbc
cmake --preset dev
cmake --build --preset dev
ctest --preset dev
```

산출물은 `build/dev/libhwdbodbc.so` 와 `build/dev/libhwdbodbcs.so` 이다.

## 접속

DSN-less 연결 문자열 예:

```text
DRIVER={HelloWorldDB ODBC Driver};Server=127.0.0.1;Port=7410;UID=SYSTEM;PWD=HelloWorldDB;Tablespace=SYSTEM
```

- `DRIVER` 는 `odbcinst.ini` 에 등록한 이름이거나 `{/절대/경로/libhwdbodbc.so}` 이다.
- `Server`, `Port`(기본 7410), `UID`, `PWD`, `Tablespace`, `TimeZone`, `FetchSize`(기본 500)를 지원한다.
- 추가 속성: `Transport=TCP|UDP`(기본 TCP), `SSL=true|false`, `SSLCA=<CA PEM 파일>`, `SSLVERIFY=true|false`(기본 true), `SSLMinVersion=TLSv1|TLSv1.1|TLSv1.2|TLSv1.3`(기본 TLSv1.2).
- TLS 는 TCP 에만 적용한다. `SSLCA` 와 `SSLVERIFY=false` 는 함께 쓸 수 없다. 서버 인증서는 기본으로 검증하며 인증서 오류일 때만 100 ms 간격으로 최대 3회 시도한다. TLS 1.0/1.1 최소 버전을 허용하면 보안 수준을 낮추고 표준 오류에 경고를 남긴다.
- UDP 는 신뢰성 계층(조각화·ACK·재전송·중복 제거·순서 보장)을 쓰고 암호화하지 않는다. 유휴 상태에서는 서버 `sessionTimeoutMs` 의 1/3 마다 `ping` 을 보낸다. UDP 실패·세션 초과는 `08006` 으로 알린다.
- DSN 파일(`odbc.ini`)은 사용자 `ODBCINI`·`$HOME/.odbc.ini`, 시스템 `ODBCSYSINI/odbc.ini`, `/etc/odbc.ini` 순으로 읽는다. **비밀번호는 DSN 파일에 저장하지 않는다.** `SQLConnect` 의 비밀번호 인자나 연결 문자열 `PWD` 로 넘긴다.

### 등록 예시

```ini
[HelloWorldDB ODBC Driver]
Description=HelloWorldDB ODBC Driver
Driver=/usr/lib/x86_64-linux-gnu/odbc/libhwdbodbc.so
Setup=/usr/lib/x86_64-linux-gnu/odbc/libhwdbodbcs.so
DriverODBCVer=03.80
```

```ini
[HelloWorldDB]
Driver=HelloWorldDB ODBC Driver
Server=127.0.0.1
Port=7410
UID=SYSTEM
Tablespace=SYSTEM
```

```sh
isql -v HelloWorldDB SYSTEM
iusql -v HelloWorldDB SYSTEM
```

## 설치·패키지

```sh
# 빌드 결과를 <prefix>/lib/<multiarch>/odbc 또는 <prefix>/lib/odbc 에 설치
scripts/install.sh --prefix /usr/local --preset release

# 설치 파일 제거 (DSN·odbcinst 등록은 지우지 않는다)
scripts/uninstall.sh --prefix /usr/local

# tar.gz + SHA256SUMS + 가능하면 .deb
scripts/package.sh --preset release --output dist
```

- 설치 스크립트는 시스템 `/etc/odbcinst.ini` 를 수정하지 않는다. 예시 파일을 `<prefix>/share/doc/helloworlddb-odbc/` 에 둔다.
- `odbcinst -i -d -f odbcinst.ini.example`, `odbcinst -i -s -f odbc.ini.example -n <DSN>` 로 등록할 수 있다. 시험은 `ODBCSYSINI`·`ODBCINI` 로 격리한다.
- 배포 패키지는 `.deb` 를 우선하고 `tar.gz` 를 함께 만든다. `SHA256SUMS` 를 생성하며 개인 서명 키는 저장소에 두지 않고 배포 담당자가 `gpg --detach-sign` 등으로 릴리스 서명을 붙이는 정책이다.

## 지원 범위와 한계

- ODBC 목표: **3.8 Core** + 트랜잭션·카탈로그. `SQL_DRIVER_ODBC_VER` 는 `03.80`, `SQL_ODBC_INTERFACE_CONFORMANCE` 는 `SQL_OIC_CORE` 이다.
- ANSI 경로 문자열은 UTF-8 로 고정한다. W 경로 `SQLWCHAR` 는 2바이트 UTF-16 이며 4바이트 빌드는 구성 시 거부한다.
- 18개 서버 타입(INTERVAL 13개 포함)과 BIGINT·38자리 DECIMAL·timezone 문자열의 정밀도를 보존한다.
- 구현: 핸들·진단·속성, TCP/TLS/UDP, SCRAM-SHA-256, 직접 실행·prepared·describe, 파라미터 배열·descriptor·NEED_DATA/`SQLPutData`, 트랜잭션·`SQLCancel`·query/connection timeout·`SQL_ATTR_RESET_CONNECTION`, 카탈로그·타입 정보·능력 보고, `SQLNativeSql` escape.
- 초기 제외: 비동기 ODBC, 스크롤·갱신 커서, bookmark, 출력 파라미터, 저장 프로시저, 분산 트랜잭션, 4바이트 `SQLWCHAR`. `SQLDrivers`/`SQLDataSources` 는 Manager 담당으로 export 하지 않는다.
- 드라이버는 로컬 유닉스 소켓 채널을 쓰지 않는다. `tcp.enabled=false` 인 서버에는 ODBC 로 접속할 수 없다.
- `SQLDriverConnect` 의 PROMPT/COMPLETE 계열은 GUI 설정 UI 없이 필요한 값이 모두 있을 때만 무인 접속한다. 값이 빠지면 `HYC00` 이다. `SQL_ATTR_QUIET_MODE` 는 저장만 한다.
- 이번 호스트에서 실행하지 못한 범위: macOS 실제 빌드·앱, 다른 최소 배포판, 32비트 빌드, DBeaver/LibreOffice 화면 검증. Debian 13 x86_64에서 GCC 14.2.0 / CMake 4.4.4 / unixODBC 2.3.12 / OpenSSL 3.5.10 / Node.js 26.15.1 로 `dev`·`release`·`asan`을 실행했다.

## 개발 문서

- [개발 계획과 진행 상황](PROGRESS.md)
- [개발 환경과 목표 앱](docs/environment.md)
- [API·속성·길이 계약](docs/api-support.md)
- [타입·버퍼 계약](docs/type-mapping.md)
- [서버 기능·진단·수명 계약](docs/server-dependencies.md)
- [설계 기본안](docs/design.md)
- [의존성과 배포 정책](docs/dependencies.md)
- [검증 기록과 시험 ID](docs/verification.md)
