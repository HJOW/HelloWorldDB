#!/usr/bin/env bash
# install.sh 가 설치한 HelloWorldDB unixODBC 드라이버 파일을 제거한다. (UO-12)
#
# 사용법:
#   scripts/uninstall.sh [--prefix /usr/local] [--libdir DIR]
#
# odbcinst.ini/odbc.ini 사용자·시스템 설정과 DSN 은 지우지 않는다. 필요하면 odbcinst -u 로 따로 제거한다.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PREFIX="/usr/local"
LIBDIR=""

while [[ $# -gt 0 ]]; do
    case "$1" in
        --prefix)
            [[ $# -ge 2 ]] || { printf 'uninstall.sh: --prefix 값이 필요하다\n' >&2; exit 2; }
            PREFIX="$2"; shift 2 ;;
        --libdir)
            [[ $# -ge 2 ]] || { printf 'uninstall.sh: --libdir 값이 필요하다\n' >&2; exit 2; }
            LIBDIR="$2"; shift 2 ;;
        -h|--help)
            sed -n '2,9p' "$0" | sed 's/^# \{0,1\}//'
            exit 0 ;;
        *)
            printf 'uninstall.sh: 알 수 없는 인자: %s\n' "$1" >&2; exit 2 ;;
    esac
done

if [[ -z "${LIBDIR}" ]]; then
    if [[ "${PREFIX}" == "/usr" ]] && command -v dpkg-architecture >/dev/null 2>&1; then
        MULTIARCH="$(dpkg-architecture -qDEB_HOST_MULTIARCH 2>/dev/null || true)"
        if [[ -n "${MULTIARCH}" ]]; then LIBDIR="${PREFIX}/lib/${MULTIARCH}/odbc"; fi
    fi
    LIBDIR="${LIBDIR:-${PREFIX}/lib/odbc}"
fi

removed=0
for file in \
    "${LIBDIR}/libhwdbodbc.so" "${LIBDIR}/libhwdbodbc.so.0" "${LIBDIR}"/libhwdbodbc.so.0.* \
    "${LIBDIR}/libhwdbodbcs.so" "${LIBDIR}/libhwdbodbcs.so.0" "${LIBDIR}"/libhwdbodbcs.so.0.*; do
    if [[ -e "${file}" || -L "${file}" ]]; then
        rm -f "${file}"
        removed=$((removed + 1))
    fi
done
docdir="${PREFIX}/share/doc/helloworlddb-odbc"
if [[ -d "${docdir}" ]]; then
    rm -f "${docdir}/odbcinst.ini.example" "${docdir}/odbc.ini.example" "${docdir}/README.md"
    rmdir "${docdir}" 2>/dev/null || true
fi
if [[ "${removed}" -eq 0 ]]; then
    printf 'uninstall.sh: %s 에 설치된 HelloWorldDB ODBC 파일이 없다\n' "${LIBDIR}"
else
    printf 'uninstall.sh: %s 에서 %d개 파일을 제거했다. odbcinst/DSN 등록은 남아 있으므로 필요하면 odbcinst -u 로 제거한다.\n' "${LIBDIR}" "${removed}"
fi
