#!/usr/bin/env bash
# 배포용 tar.gz 와 .deb 패키지를 만든다. (UO-12.6)
#
# 사용법:
#   scripts/package.sh [--preset dev|release|asan] [--output dist]
#
#  - tar.gz: lib/odbc 아래 드라이버·Setup 라이브러리, odbcinst.ini.example, odbc.ini.example, README
#  - .deb: dpkg-deb 가 있으면 같은 내용을 usr/lib/<multiarch>/odbc 와 usr/share/doc 에 담아 만든다.
#  - SHA256SUMS 를 함께 만든다. 서명은 저장소에 개인 키를 두지 않고, 배포 담당자가
#    gpg --detach-sign --armor SHA256SUMS 같은 방법으로 릴리스 서명을 붙인다.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PRESET="release"
OUTPUT="${ROOT}/dist"

while [[ $# -gt 0 ]]; do
    case "$1" in
        --preset)
            [[ $# -ge 2 ]] || { printf 'package.sh: --preset 값이 필요하다\n' >&2; exit 2; }
            PRESET="$2"; shift 2 ;;
        --output)
            [[ $# -ge 2 ]] || { printf 'package.sh: --output 값이 필요하다\n' >&2; exit 2; }
            OUTPUT="$2"; shift 2 ;;
        -h|--help)
            sed -n '2,11p' "$0" | sed 's/^# \{0,1\}//'
            exit 0 ;;
        *)
            printf 'package.sh: 알 수 없는 인자: %s\n' "$1" >&2; exit 2 ;;
    esac
done

VERSION="$(sed -n 's/^project(.* VERSION \([0-9][0-9.]*\).*/\1/p' "${ROOT}/CMakeLists.txt" | head -n 1)"
[[ -n "${VERSION}" ]] || VERSION="0.1.0"
BUILD="${ROOT}/build/${PRESET}"
DRIVER_FILE="$(find "${BUILD}" -maxdepth 1 -type f -name 'libhwdbodbc.so.0.*' | head -n 1 || true)"
SETUP_FILE="$(find "${BUILD}" -maxdepth 1 -type f -name 'libhwdbodbcs.so.0.*' | head -n 1 || true)"
if [[ -z "${DRIVER_FILE}" || -z "${SETUP_FILE}" ]]; then
    printf 'package.sh: %s 에 빌드 결과가 없다. 먼저 빌드하십시오.\n' "${BUILD}" >&2
    exit 1
fi

ARCH="$(uname -m)"
[[ "${ARCH}" == "x86_64" ]] && DEB_ARCH="amd64" || DEB_ARCH="${ARCH}"
if command -v dpkg-architecture >/dev/null 2>&1; then
    MULTIARCH="$(dpkg-architecture -qDEB_HOST_MULTIARCH 2>/dev/null || true)"
    DEB_ARCH="$(dpkg-architecture -qDEB_HOST_ARCH 2>/dev/null || echo "${DEB_ARCH}")"
fi
MULTIARCH="${MULTIARCH:-${ARCH}-linux-gnu}"
BASE="helloworlddb-odbc-${VERSION}-${ARCH}"
STAGE="${OUTPUT}/${BASE}"
rm -rf "${STAGE}" "${OUTPUT}/${BASE}.tar.gz" "${OUTPUT}/${BASE}.deb"
mkdir -p "${STAGE}/lib/odbc" "${STAGE}/share/doc/helloworlddb-odbc"
DRIVER_NAME="$(basename "${DRIVER_FILE}")"
SETUP_NAME="$(basename "${SETUP_FILE}")"
install -m 0755 "${DRIVER_FILE}" "${STAGE}/lib/odbc/${DRIVER_NAME}"
install -m 0755 "${SETUP_FILE}" "${STAGE}/lib/odbc/${SETUP_NAME}"
ln -sfn "${DRIVER_NAME}" "${STAGE}/lib/odbc/libhwdbodbc.so.0"
ln -sfn "libhwdbodbc.so.0" "${STAGE}/lib/odbc/libhwdbodbc.so"
ln -sfn "${SETUP_NAME}" "${STAGE}/lib/odbc/libhwdbodbcs.so.0"
ln -sfn "libhwdbodbcs.so.0" "${STAGE}/lib/odbc/libhwdbodbcs.so"
cat > "${STAGE}/lib/odbc/odbcinst.ini.example" <<'EOF'
[HelloWorldDB ODBC Driver]
Description=HelloWorldDB ODBC Driver
Driver=/usr/lib/x86_64-linux-gnu/odbc/libhwdbodbc.so
Setup=/usr/lib/x86_64-linux-gnu/odbc/libhwdbodbcs.so
DriverODBCVer=03.80
EOF
cp "${ROOT}/odbc.ini.example" "${STAGE}/lib/odbc/odbc.ini.example"
cp "${ROOT}/README.md" "${STAGE}/share/doc/helloworlddb-odbc/README.md"

tar -C "${STAGE}" -czf "${OUTPUT}/${BASE}.tar.gz" .

if command -v dpkg-deb >/dev/null 2>&1; then
    DEB="${OUTPUT}/${BASE}"
    mkdir -p "${DEB}/DEBIAN" "${DEB}/usr/lib/${MULTIARCH}/odbc" "${DEB}/usr/share/doc/helloworlddb-odbc"
    install -m 0755 "${DRIVER_FILE}" "${DEB}/usr/lib/${MULTIARCH}/odbc/${DRIVER_NAME}"
    install -m 0755 "${SETUP_FILE}" "${DEB}/usr/lib/${MULTIARCH}/odbc/${SETUP_NAME}"
    ln -sfn "${DRIVER_NAME}" "${DEB}/usr/lib/${MULTIARCH}/odbc/libhwdbodbc.so.0"
    ln -sfn "libhwdbodbc.so.0" "${DEB}/usr/lib/${MULTIARCH}/odbc/libhwdbodbc.so"
    ln -sfn "${SETUP_NAME}" "${DEB}/usr/lib/${MULTIARCH}/odbc/libhwdbodbcs.so.0"
    ln -sfn "libhwdbodbcs.so.0" "${DEB}/usr/lib/${MULTIARCH}/odbc/libhwdbodbcs.so"
    cp "${ROOT}/odbc.ini.example" "${DEB}/usr/share/doc/helloworlddb-odbc/odbc.ini.example"
    cp "${ROOT}/README.md" "${DEB}/usr/share/doc/helloworlddb-odbc/README.md"
    cat > "${DEB}/usr/share/doc/helloworlddb-odbc/odbcinst.ini.example" <<EOF
[HelloWorldDB ODBC Driver]
Description=HelloWorldDB ODBC Driver
Driver=/usr/lib/${MULTIARCH}/odbc/libhwdbodbc.so
Setup=/usr/lib/${MULTIARCH}/odbc/libhwdbodbcs.so
DriverODBCVer=03.80
EOF
    SIZE="$(du -sk "${DEB}" | awk '{print $1}')"
    cat > "${DEB}/DEBIAN/control" <<EOF
Package: helloworlddb-odbc
Version: ${VERSION}
Section: database
Priority: optional
Architecture: ${DEB_ARCH}
Installed-Size: ${SIZE}
Depends: unixodbc, libodbcinst2, libssl3t64 | libssl3, libicu76 | libicu72
Description: HelloWorldDB unixODBC driver and setup library
 Pure native unixODBC driver for HelloWorldDB 3.8 Core plus a separate ConfigDSN setup library.
EOF
    dpkg-deb --build "${DEB}" "${OUTPUT}/${BASE}.deb" >/dev/null
    rm -rf "${DEB}"
fi

(
    cd "${OUTPUT}"
    sha256sum "${BASE}.tar.gz" > SHA256SUMS
    if [[ -f "${BASE}.deb" ]]; then sha256sum "${BASE}.deb" >> SHA256SUMS; fi
)
printf 'Packaged %s in %s\n' "${BASE}" "${OUTPUT}"
