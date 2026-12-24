#!/usr/bin/env bash
# HelloWorldDB unixODBC 드라이버와 Setup 라이브러리를 설치한다. (UO-12)
#
# 사용법:
#   scripts/install.sh [--prefix /usr/local] [--libdir DIR] [--preset release] [--ldconfig]
#
#  - 기본 라이브러리 디렉터리는 prefix 가 /usr 이면 Debian multiarch 경로
#    (/usr/lib/<multiarch>/odbc), 그 밖에는 <prefix>/lib/odbc 이다.
#  - odbcinst.ini/odbc.ini 시스템 설정은 바꾸지 않는다. 설치한 예시 파일과 안내만 남긴다.
#  - --ldconfig 는 ldconfig 를 실행한다. root 가 아니면 경고만 남긴다.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PREFIX="/usr/local"
LIBDIR=""
PRESET="release"
RUN_LDCONFIG=0

while [[ $# -gt 0 ]]; do
    case "$1" in
        --prefix)
            [[ $# -ge 2 ]] || { printf 'install.sh: --prefix 값이 필요하다\n' >&2; exit 2; }
            PREFIX="$2"; shift 2 ;;
        --libdir)
            [[ $# -ge 2 ]] || { printf 'install.sh: --libdir 값이 필요하다\n' >&2; exit 2; }
            LIBDIR="$2"; shift 2 ;;
        --preset)
            [[ $# -ge 2 ]] || { printf 'install.sh: --preset 값이 필요하다\n' >&2; exit 2; }
            PRESET="$2"; shift 2 ;;
        --ldconfig)
            RUN_LDCONFIG=1; shift ;;
        -h|--help)
            sed -n '2,12p' "$0" | sed 's/^# \{0,1\}//'
            exit 0 ;;
        *)
            printf 'install.sh: 알 수 없는 인자: %s\n' "$1" >&2; exit 2 ;;
    esac
done

BUILD="${ROOT}/build/${PRESET}"
DRIVER_FILE="$(find "${BUILD}" -maxdepth 1 -type f -name 'libhwdbodbc.so.0.*' | head -n 1 || true)"
SETUP_FILE="$(find "${BUILD}" -maxdepth 1 -type f -name 'libhwdbodbcs.so.0.*' | head -n 1 || true)"
if [[ -z "${DRIVER_FILE}" || -z "${SETUP_FILE}" ]]; then
    printf 'install.sh: %s 에 빌드 결과가 없다. cmake --preset %s && cmake --build --preset %s 를 먼저 실행하십시오.\n' "${BUILD}" "${PRESET}" "${PRESET}" >&2
    exit 1
fi

if [[ -z "${LIBDIR}" ]]; then
    if [[ "${PREFIX}" == "/usr" ]] && command -v dpkg-architecture >/dev/null 2>&1; then
        MULTIARCH="$(dpkg-architecture -qDEB_HOST_MULTIARCH 2>/dev/null || true)"
        if [[ -n "${MULTIARCH}" ]]; then LIBDIR="${PREFIX}/lib/${MULTIARCH}/odbc"; fi
    fi
    LIBDIR="${LIBDIR:-${PREFIX}/lib/odbc}"
fi

DRIVER_NAME="$(basename "${DRIVER_FILE}")"
SETUP_NAME="$(basename "${SETUP_FILE}")"
DRIVER_LINK="${DRIVER_NAME%%.*}.so.0"
SETUP_LINK="${SETUP_NAME%%.*}.so.0"
mkdir -p "${LIBDIR}" "${PREFIX}/share/doc/helloworlddb-odbc"
install -m 0755 "${DRIVER_FILE}" "${LIBDIR}/${DRIVER_NAME}"
install -m 0755 "${SETUP_FILE}" "${LIBDIR}/${SETUP_NAME}"
ln -sfn "${DRIVER_NAME}" "${LIBDIR}/${DRIVER_LINK}"
ln -sfn "${DRIVER_LINK}" "${LIBDIR}/libhwdbodbc.so"
ln -sfn "${SETUP_NAME}" "${LIBDIR}/${SETUP_LINK}"
ln -sfn "${SETUP_LINK}" "${LIBDIR}/libhwdbodbcs.so"

cat > "${PREFIX}/share/doc/helloworlddb-odbc/odbcinst.ini.example" <<EOF
[HelloWorldDB ODBC Driver]
Description=HelloWorldDB ODBC Driver
Driver=${LIBDIR}/libhwdbodbc.so
Setup=${LIBDIR}/libhwdbodbcs.so
DriverODBCVer=03.80
EOF
cp "${ROOT}/odbc.ini.example" "${PREFIX}/share/doc/helloworlddb-odbc/odbc.ini.example"
cp "${ROOT}/README.md" "${PREFIX}/share/doc/helloworlddb-odbc/README.md"

if [[ "${RUN_LDCONFIG}" -eq 1 ]]; then
    if [[ "$(id -u)" -eq 0 ]]; then
        ldconfig
    else
        printf 'install.sh: 경고: root 가 아니어서 ldconfig 를 실행하지 않았다. 관리자가 ldconfig 또는 LD_LIBRARY_PATH 를 설정해야 한다.\n' >&2
    fi
fi

printf 'HelloWorldDB ODBC Driver installed under %s\n' "${LIBDIR}"
printf 'Register the driver with the example in %s/share/doc/helloworlddb-odbc/odbcinst.ini.example\n' "${PREFIX}"
printf 'Do not store passwords in DSN files.\n'
