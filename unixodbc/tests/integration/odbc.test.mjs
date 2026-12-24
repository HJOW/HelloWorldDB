/**
 * unixODBC 드라이버 통합 시험이다.
 *
 * 실제 `rdbms` 데몬과 unixODBC Manager 를 거쳐 다음을 확인한다.
 *  - 핵심 CRUD·타입·준비 문장·descriptor/배열·실행 시 데이터·트랜잭션·카탈로그 (hwdb_dm_cases core)
 *  - 직접 dlopen reset·함수 보고·속성 검사 (hwdb_reset_probe)
 *  - 프로토콜 저수준 인증·결함 주입 (hwdb_protocol_probe)
 *  - DSN·DSN-less·DSN 절대 경로·로그인 시간 제한·원격 CONNECT 거부
 *  - TLS(검증 기본, CA, 검증 끄기, 재시도, 최소 버전)와 isql/iusql
 *  - UDP 신뢰성 계층의 유실·중복·순서 뒤바뀜·분할·세션 유지·실패 진단
 *  - Setup 라이브러리·odbcinst 등록/제거·isql/iusql
 *  - 10개 세션 동시성과 maxConnections 거절
 */
import assert from 'node:assert/strict';
import { spawn, spawnSync } from 'node:child_process';
import { pbkdf2Sync, createHmac } from 'node:crypto';
import dgram from 'node:dgram';
import fs from 'node:fs';
import net from 'node:net';
import os from 'node:os';
import path from 'node:path';
import test from 'node:test';
import tls from 'node:tls';

import { fileURLToPath } from 'node:url';
import { TestServer } from '../helpers/server.mjs';

/** unixodbc 프로젝트 루트 절대 경로이다. 설치 스크립트 시험에서 쓴다. */
const projectRoot = fileURLToPath(new URL('../../', import.meta.url));

/** 시험 대상 및 도우미 실행 파일 경로이다. CTest 가 절대 경로로 넘긴다. */
const driverLibrary = process.env.HWDB_ODBC_LIBRARY;
const setupLibrary = process.env.HWDB_ODBC_SETUP_LIBRARY;
const dmCases = process.env.HWDB_DM_CASES;
const resetProbe = process.env.HWDB_RESET_PROBE;
const protocolProbe = process.env.HWDB_PROTOCOL_PROBE;
const setupProbe = process.env.HWDB_SETUP_PROBE;
const isqlPath = process.env.HWDB_ISQL;
const iusqlPath = process.env.HWDB_IUSQL;
const odbcinstPath = process.env.HWDB_ODBCINST;

/** 실행 파일을 실행하고 종료 코드·표준 출력·표준 오류·경과 시간을 돌려준다. */
function run(executable, args, options = {}) {
  return new Promise((resolve, reject) => {
    const started = Date.now();
    const child = spawn(executable, args, {
      cwd: options.cwd,
      env: { ...process.env, ...(options.env ?? {}) },
      stdio: [options.stdin === undefined ? 'ignore' : 'pipe', 'pipe', 'pipe'],
    });
    let stdout = '', stderr = '';
    child.stdout.on('data', chunk => (stdout += chunk.toString('utf8')));
    child.stderr.on('data', chunk => (stderr += chunk.toString('utf8')));
    const timer = setTimeout(() => {
      child.kill('SIGKILL');
      reject(new Error(`timeout: ${executable} ${args.join(' ')}`));
    }, options.timeout ?? 120_000);
    child.once('error', error => { clearTimeout(timer); reject(error); });
    child.once('close', (status, signal) => {
      clearTimeout(timer);
      resolve({ status, signal, stdout, stderr, elapsed: Date.now() - started });
    });
    if (options.stdin !== undefined) {
      child.stdin.end(options.stdin);
    }
  });
}

/** 격리된 ODBCSYSINI/ODBCINI 와 드라이버 등록 파일을 만든다. 임시 디렉토리는 시험 종료 시 지운다. */
function makeOdbcEnv(t, options = {}) {
  const root = fs.mkdtempSync(path.join(os.tmpdir(), 'hwdb-uo-'));
  const sysdir = path.join(root, 'sys');
  fs.mkdirSync(sysdir);
  const odbcini = path.join(root, 'user.ini');
  fs.writeFileSync(odbcini, '', 'utf8');
  const entry = path.join(sysdir, 'odbcinst.ini');
  fs.writeFileSync(entry, [
    '[HelloWorldDB ODBC Driver]',
    'Description=HelloWorldDB ODBC Driver',
    `Driver=${driverLibrary}`,
    `Setup=${setupLibrary}`,
    'DriverODBCVer=03.80',
    '',
  ].join('\n'), 'utf8');
  t.after(() => fs.rmSync(root, { recursive: true, force: true }));
  return {
    root, sysdir, odbcini, odbcinstIni: entry,
    env: {
      ODBCSYSINI: sysdir,
      ODBCINI: odbcini,
      HOME: root,
      LANG: 'C.UTF-8',
      LC_ALL: 'C.UTF-8',
      HWDB_TEST_DRIVER: '{HelloWorldDB ODBC Driver}',
    },
  };
}

/** 실제 서버를 띄우고 Manager 경유 핵심 시나리오를 실행한다. */
test('T-EXEC/T-META/T-ROW(T)/T-TYPE/T-PREPARE/T-DESC/T-DAE/T-TXN/T-CATALOG core', { timeout: 180_000 }, async t => {
  const server = await TestServer.start(t, {
    tcp: { enabled: true, host: '127.0.0.1' },
    udp: { enabled: true, host: '127.0.0.1' },
  });
  const odbc = makeOdbcEnv(t);
  const result = await run(dmCases, [String(server.port), 'core'], { env: odbc.env });
  assert.equal(result.status, 0, result.stdout + result.stderr);
  assert.match(result.stdout, /PASS/);
  assert.match(result.stdout, /ODBC SQL\/types\/partial data\/cursor limit PASS/);
  assert.match(result.stdout, /ODBC prepare\/describe\/bind\/reexecute\/no-side-effects\/privilege\/invalidation PASS/);
  assert.match(result.stdout, /ODBC descriptor sharing\/row arrays\/packed offsets\/parameter arrays PASS/);
  assert.match(result.stdout, /ODBC data-at-execution\/Unicode\/binary\/NULL\/arrays\/cancel PASS/);
  assert.match(result.stdout, /ODBC transactions\/ENV\/cursor\/lock\+CPU cancel\/timeouts\/reuse PASS/);
  assert.match(result.stdout, /ODBC catalog\/info\/typeinfo\/MoreResults PASS/);
  const reset = await run(resetProbe, [driverLibrary, String(server.port)], { env: odbc.env });
  assert.equal(reset.status, 0, reset.stdout + reset.stderr);
  assert.match(reset.stdout, /DIRECT reset\/rollback\/NULL tablespace\/timezone\/buffers\/relogin failure\/function reporting PASS/);
});

test('T-CONNECT DSN·DSN-less 절대 경로·누락 DSN 진단', { timeout: 120_000 }, async t => {
  const server = await TestServer.start(t, { tcp: { enabled: true, host: '127.0.0.1' }, udp: { enabled: false } });
  const odbc = makeOdbcEnv(t);
  fs.writeFileSync(odbc.odbcini, [
    '[hwdb_test]',
    'Driver=HelloWorldDB ODBC Driver',
    'Server=127.0.0.1',
    `Port=${server.port}`,
    'UID=SYSTEM',
    'Tablespace=SYSTEM',
    'FetchSize=4',
    '',
  ].join('\n'), 'utf8');
  const dsn = await run(dmCases, [String(server.port), 'dsn'], { env: { ...odbc.env, HWDB_TEST_DSN: 'hwdb_test' } });
  assert.equal(dsn.status, 0, dsn.stdout + dsn.stderr);
  assert.match(dsn.stdout, /PASS/);
  const missing = await run(dmCases, [String(server.port), 'dsn'], { env: { ...odbc.env, HWDB_TEST_DSN: 'missing_dsn' } });
  assert.notEqual(missing.status, 0);
  assert.match(missing.stdout + missing.stderr, /IM002/);
  // DRIVER={절대 경로} 로 DSN 없이 접속한다.
  const absolute = await run(dmCases, [String(server.port), 'simple'], {
    env: { ...odbc.env, HWDB_TEST_DRIVER: `{${driverLibrary}}` },
  });
  assert.equal(absolute.status, 0, absolute.stdout + absolute.stderr);
});

test('T-CONNECT 로그인 시간 제한은 응답 없는 서버에서 HYT01 로 끝나고 정리된다', { timeout: 60_000 }, async t => {
  const sockets = new Set();
  const server = net.createServer(socket => { sockets.add(socket); socket.on('error', () => {}); });
  await new Promise(resolve => server.listen(0, '127.0.0.1', resolve));
  const port = server.address().port;
  t.after(async () => { for (const socket of sockets) socket.destroy(); await new Promise(resolve => server.close(resolve)); });
  const odbc = makeOdbcEnv(t);
  const result = await run(dmCases, [String(port), 'login-timeout'], { env: odbc.env });
  assert.equal(result.status, 0, result.stdout + result.stderr);
  assert.match(result.stdout, /LOGIN_TIMEOUT_STATE=HYT01/);
  const elapsed = Number(/ELAPSED=(\d+)/.exec(result.stdout)?.[1] ?? 99999);
  assert.ok(elapsed >= 800 && elapsed < 5000, `elapsed=${elapsed}`);
});

/**
 * 메시지 하나를 4바이트 빅엔디언 길이 프레임으로 감싼다.
 * @param {Buffer|string|object} message 본문
 * @returns {Buffer} 프레임 바이트열
 */
function frame(message) {
  const body = Buffer.isBuffer(message) ? message : Buffer.from(typeof message === 'string' ? message : JSON.stringify(message), 'utf8');
  const header = Buffer.alloc(4);
  header.writeUInt32BE(body.length, 0);
  return Buffer.concat([header, body]);
}

/**
 * 가짜 TCP 서버를 띄우고 요청 메시지를 onMessage 콜백으로 전달한다.
 * @param {object} t node:test 시험 컨텍스트
 * @param {function(object, object): void} onMessage 요청 처리 콜백
 * @returns {Promise<number>} 서버 포트
 */
async function startFake(t, onMessage) {
  const sockets = new Set();
  const server = net.createServer(socket => {
    sockets.add(socket);
    socket.on('error', () => {});
    socket.on('close', () => sockets.delete(socket));
    let data = Buffer.alloc(0);
    socket.on('data', part => {
      data = Buffer.concat([data, part]);
      while (data.length >= 4 && data.length >= 4 + data.readUInt32BE(0)) {
        const length = data.readUInt32BE(0);
        if (length === 0) break;
        const text = data.subarray(4, 4 + length).toString('utf8');
        data = data.subarray(4 + length);
        let message;
        try { message = JSON.parse(text); } catch { continue; }
        onMessage(socket, message);
      }
    });
  });
  await new Promise((resolve, reject) => { server.once('error', reject); server.listen(0, '127.0.0.1', resolve); });
  const port = server.address().port;
  t.after(async () => { for (const socket of sockets) socket.destroy(); await new Promise(resolve => server.close(resolve)); });
  return port;
}
/** 테스트용 helloOk 응답 객체를 만든다. */
const helloOk = id => ({ id, type: 'helloOk', version: 1, mechanism: 'SCRAM-SHA-256', maxMessageBytes: 16777216, server: 'test', defaultFetchSize: 500 });

test('T-PROTO/T-AUTH 실제 서버 인증·잘못된 비밀번호·NULL 테이블스페이스·NFKC', { timeout: 120_000 }, async t => {
  const server = await TestServer.start(t, { tcp: { enabled: true, host: '127.0.0.1' }, udp: { enabled: false } });
  const odbc = makeOdbcEnv(t);
  const basic = await run(protocolProbe, [String(server.port), 'basic'], { env: odbc.env });
  assert.equal(basic.status, 0, basic.stdout + basic.stderr);
  const wrong = await run(protocolProbe, [String(server.port), 'wrong'], { env: odbc.env });
  assert.equal(wrong.status, 0, wrong.stdout + wrong.stderr);
  const nullspace = await run(protocolProbe, [String(server.port), 'nullspace'], { env: odbc.env });
  assert.equal(nullspace.status, 0, nullspace.stdout + nullspace.stderr);
  const create = await run(dmCases, [String(server.port), 'exec'], {
    env: { ...odbc.env, HWDB_TEST_SQL: "ALTER USER SYSTEM IDENTIFIED BY 'Ａ①가\u0301😀'" },
  });
  assert.equal(create.status, 0, create.stdout + create.stderr);
  const nfkc = await run(protocolProbe, [String(server.port), 'nfkc'], { env: odbc.env });
  assert.equal(nfkc.status, 0, nfkc.stdout + nfkc.stderr);
});

test('T-PROTO/T-AUTH 결함 주입: 시간 예산·취소 경합·잘못된 응답·프레임 분할', { timeout: 120_000 }, async t => {
  const odbc = makeOdbcEnv(t);
  {
    const port = await startFake(t, (socket, message) => {
      if (message.type === 'hello') setTimeout(() => socket.write(frame(helloOk(message.id))), 700);
      if (message.type === 'authStart') {
        const nonce = message.clientFirst.split(',r=')[1];
        setTimeout(() => socket.write(frame({ id: message.id, type: 'authChallenge', serverFirst: `r=${nonce}SERVER,s=c2FsdA==,i=4096` })), 700);
      }
    });
    const result = await run(protocolProbe, [String(port), 'login-budget'], { env: odbc.env });
    assert.equal(result.status, 2, result.stderr);
    assert.match(result.stderr, /STATE=HYT01/);
    assert.ok(result.elapsed < 4000, `login budget elapsed=${result.elapsed}`);
  }
  for (const scenario of ['query-timeout', 'cancel-desync', 'timeout-completed', 'send-timeout']) {
    let first, serverFirst, executionId, executions = 0;
    const port = await startFake(t, (socket, message) => {
      if (message.type === 'hello') return socket.write(frame({ ...helloOk(message.id), capabilities: ['cancel'] }));
      if (message.type === 'authStart') {
        first = message.clientFirst.slice(3);
        serverFirst = `r=${first.split(',r=')[1]}SERVER,s=c2FsdA==,i=4096`;
        return socket.write(frame({ id: message.id, type: 'authChallenge', serverFirst }));
      }
      if (message.type === 'authFinish') {
        const auth = `${first},${serverFirst},${message.clientFinal.split(',p=')[0]}`;
        const salted = pbkdf2Sync('HelloWorldDB', 'salt', 4096, 32, 'sha256');
        const hmac = (key, text) => createHmac('sha256', key).update(text).digest();
        const signature = hmac(hmac(salted, 'Server Key'), auth).toString('base64');
        socket.write(frame({ id: message.id, type: 'authOk', serverFinal: `v=${signature}`,
          session: { id: 1, user: 'SYSTEM', tablespace: 'SYSTEM', timeZone: '+00:00', autocommit: true } }));
        if (scenario === 'send-timeout') socket.pause();
        return;
      }
      const rows = (id, value) => ({ id, type: 'rows', columns: [{ name: 'N', typeName: 'INTEGER', declared: 'INTEGER' }], rows: [[value]], hasMore: false });
      if (message.type === 'execute') {
        executions += 1;
        if (executions === 1) executionId = message.id;
        else socket.write(frame(rows(message.id, 2)));
      }
      if (message.type === 'cancel') {
        assert.equal(message.targetId, executionId);
        socket.write(frame({ id: message.id, type: 'cancelAck', targetId: executionId, status: scenario === 'timeout-completed' ? 'tooLate' : 'accepted' }));
        if (scenario === 'query-timeout') socket.write(frame({ id: executionId, type: 'error', sqlState: '57014', code: 8010, message: 'Statement was cancelled.' }));
        if (scenario === 'timeout-completed') setTimeout(() => socket.write(frame(rows(executionId, 1))), 100);
      }
      if (message.type === 'close') socket.end(frame({ id: message.id, type: 'bye' }));
    });
    const result = await run(protocolProbe, [String(port), scenario], { env: odbc.env });
    assert.equal(result.status, 0, result.stdout + result.stderr);
    assert.match(result.stdout, new RegExp(`PASS ${scenario}`));
    assert.equal(executions, scenario === 'send-timeout' ? 0 : scenario === 'cancel-desync' ? 1 : 2);
  }
  const defects = [
    ['응답 id 불일치', id => frame(helloOk(id + 1)), '08S01'],
    ['모르는 응답 종류', id => frame({ id, type: 'unknown' }), '08S01'],
    ['중복 JSON 키', id => frame(`{"id":${id},"type":"helloOk","id":${id}}`), '08S01'],
    ['잘못된 UTF-8', () => frame(Buffer.from([0xff])), '22021'],
    ['인증 전 64KiB 초과', () => { const header = Buffer.alloc(4); header.writeUInt32BE(65537); return header; }, '08S01'],
    ['길이 0', () => Buffer.alloc(4), '08S01'],
    ['잘못된 JSON', () => frame('{'), '08S01'],
    ['잘못된 필드 타입', id => frame({ ...helloOk(id), defaultFetchSize: '500' }), '08S01'],
    ['서버 종료 id 0', () => frame({ id: 0, type: 'error', sqlState: '57P01', code: 6003, message: 'Server is shutting down.' }), '57P01'],
    ['잘못된 오류 SQLSTATE', () => frame({ id: 0, type: 'error', sqlState: 'invalid', code: 6003, message: 'Invalid.' }), '08S01'],
    ['너무 깊은 JSON', id => frame(`{"id":${id},"x":${'['.repeat(70)}0${']'.repeat(70)}}`), '08S01'],
  ];
  for (const [name, response, state] of defects) {
    const port = await startFake(t, (socket, message) => socket.write(response(message.id)));
    const result = await run(protocolProbe, [String(port), 'hello'], { env: odbc.env });
    assert.equal(result.status, 2, `${name}: ${result.stderr}`);
    assert.match(result.stderr, new RegExp(`STATE=${state}`), name);
  }
  // 서버 서명 위조는 08006 으로 거부한다.
  {
    const port = await startFake(t, (socket, message) => {
      if (message.type === 'hello') return socket.write(frame(helloOk(message.id)));
      if (message.type === 'authStart') {
        const nonce = message.clientFirst.split(',r=')[1];
        return socket.write(frame({ id: message.id, type: 'authChallenge', serverFirst: `r=${nonce}SERVER,s=c2FsdA==,i=4096` }));
      }
      if (message.type === 'authFinish') socket.end(frame({ id: message.id, type: 'authOk', serverFinal: 'v=AAAA', session: { id: 1, user: 'SYSTEM', tablespace: 'SYSTEM', timeZone: '+00:00', autocommit: true } }));
    });
    const result = await run(protocolProbe, [String(port), 'auth'], { env: odbc.env });
    assert.equal(result.status, 2, result.stderr);
    assert.match(result.stderr, /STATE=08006/);
  }
  // TCP 조각난 헤더·본문
  {
    const port = await startFake(t, (socket, message) => {
      const data = frame(helloOk(message.id));
      socket.write(data.subarray(0, 2));
      setTimeout(() => { socket.write(data.subarray(2, 7)); setTimeout(() => socket.write(data.subarray(7)), 5); }, 5);
    });
    const result = await run(protocolProbe, [String(port), 'hello'], { env: odbc.env });
    assert.equal(result.status, 0, result.stdout + result.stderr);
  }
});

/**
 * openssl CLI 로 시험용 CA 와 서버 인증서를 만든다. SAN 에 127.0.0.1 과 localhost 를 넣는다.
 * @param {object} t node:test 시험 컨텍스트
 * @returns {{dir:string, caCert:string, serverCert:string, serverKey:string}} 인증서 파일 경로
 */
function makeCertificates(t) {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'hwdb-tls-'));
  t.after(() => fs.rmSync(dir, { recursive: true, force: true }));
  const caKey = path.join(dir, 'ca.key'), caCert = path.join(dir, 'ca.pem');
  const serverKey = path.join(dir, 'server.key'), serverCsr = path.join(dir, 'server.csr'), serverCert = path.join(dir, 'server.pem');
  const ext = path.join(dir, 'ext.cnf');
  fs.writeFileSync(ext, 'basicConstraints=CA:FALSE\nkeyUsage=digitalSignature,keyEncipherment\nextendedKeyUsage=serverAuth\nsubjectAltName=IP:127.0.0.1,DNS:localhost\n', 'utf8');
  const runOpenSsl = args => {
    const result = spawnSync('openssl', args, { encoding: 'utf8' });
    assert.equal(result.status, 0, result.stderr);
  };
  runOpenSsl(['req', '-x509', '-newkey', 'rsa:2048', '-nodes', '-keyout', caKey, '-out', caCert, '-days', '2', '-subj', '/CN=HWDB Test CA']);
  runOpenSsl(['req', '-newkey', 'rsa:2048', '-nodes', '-keyout', serverKey, '-out', serverCsr, '-subj', '/CN=127.0.0.1']);
  runOpenSsl(['x509', '-req', '-in', serverCsr, '-CA', caCert, '-CAkey', caKey, '-CAcreateserial', '-out', serverCert, '-days', '2', '-extfile', ext]);
  return { dir, caCert, serverCert, serverKey };
}

/** TLS 서버 설정 조각을 만든다. */
function tlsServerConfig(certs, minVersion) {
  return {
    tcp: { enabled: true, host: '127.0.0.1', ssl: { certPath: certs.serverCert, keyPath: certs.serverKey, minVersion } },
    udp: { enabled: false },
  };
}

test('T-TLS 인증서 검증 기본·CA·검증 끄기·재시도·TLS 최소 버전', { timeout: 120_000 }, async t => {
  const certs = makeCertificates(t);
  const odbc = makeOdbcEnv(t);
  const server = await TestServer.start(t, {
    tcp: { enabled: true, host: '127.0.0.1', ssl: { certPath: certs.serverCert, keyPath: certs.serverKey, minVersion: 'TLSv1.2' } },
    udp: { enabled: true, host: '127.0.0.1' },
  });
  const extraBase = { HWDB_TEST_CONNECTION_EXTRA: '' };
  {
    const r = await run(dmCases, [String(server.port), 'simple'], { env: { ...odbc.env, ...extraBase, HWDB_TEST_CONNECTION_EXTRA: `SSL=true;SSLCA=${certs.caCert};` } });
    assert.equal(r.status, 0, r.stdout + r.stderr);
    const big = await run(dmCases, [String(server.port), 'udp-big'], { env: { ...odbc.env, ...extraBase, HWDB_TEST_CONNECTION_EXTRA: `SSL=true;SSLCA=${certs.caCert};` } });
    assert.equal(big.status, 0, big.stdout + big.stderr);
  }
  // CA 를 신뢰하지 않으면 검증 실패 08001/8007 이고 100ms 간격으로 최대 3회 시도한다.
  {
    const r = await run(dmCases, [String(server.port), 'simple'], { env: { ...odbc.env, ...extraBase, HWDB_TEST_CONNECTION_EXTRA: 'SSL=true;' } });
    assert.notEqual(r.status, 0);
    assert.match(r.stdout, /CONNECT_STATE=08001 NATIVE=8007/);
    assert.match(r.stdout + r.stderr, /after 3 attempts/);
    assert.ok(r.elapsed >= 150, `certificate retry elapsed=${r.elapsed}`);
  }
  // 명시적으로 끄면 검증 없이 접속한다.
  {
    const r = await run(dmCases, [String(server.port), 'simple'], { env: { ...odbc.env, ...extraBase, HWDB_TEST_CONNECTION_EXTRA: 'SSL=true;SSLVERIFY=false;' } });
    assert.equal(r.status, 0, r.stdout + r.stderr);
  }
  for (const [extra, state] of [
    [`SSL=true;SSLCA=${certs.caCert};SSLVERIFY=false;`, 'HY024'],
    ['SSL=true;SSLCA=/nonexistent-ca.pem;', 'HY024'],
    ['SSL=true;SSLMinVersion=TLSv9;', 'HY024'],
    ['Transport=UDP;SSL=true;', 'HYC00'],
    ['Transport=UDP;SSLCA=/tmp/x;', 'HYC00'],
  ]) {
    const r = await run(dmCases, [String(server.port), 'simple'], { env: { ...odbc.env, ...extraBase, HWDB_TEST_CONNECTION_EXTRA: extra } });
    assert.notEqual(r.status, 0, extra);
    assert.match(r.stdout, new RegExp(`CONNECT_STATE=${state}`), extra);
  }
  // 기본 최소 버전 클라이언트가 TLS 1.2 서버에 접속하고, 구버전 최소 버전 허용 클라이언트도 접속한다.
  {
    const r = await run(dmCases, [String(server.port), 'simple'], {
      env: { ...odbc.env, ...extraBase, HWDB_TEST_CONNECTION_EXTRA: `SSL=true;SSLCA=${certs.caCert};SSLMinVersion=TLSv1;` },
    });
    assert.equal(r.status, 0, r.stdout + r.stderr);
    assert.match(r.stderr, /minimum version lowered to TLSv1/);
  }
  // TLS 1.3 서버(최소 1.3)에 TLS 1.3 최소 버전 클라이언트가 접속한다.
  {
    const modern = await TestServer.start(t, tlsServerConfig(certs, 'TLSv1.3'));
    const ok = await run(dmCases, [String(modern.port), 'simple'], {
      env: { ...odbc.env, ...extraBase, HWDB_TEST_CONNECTION_EXTRA: `SSL=true;SSLCA=${certs.caCert};SSLMinVersion=TLSv1.3;` },
    });
    assert.equal(ok.status, 0, ok.stdout + ok.stderr);
  }
  // 실제 협상 버전을 제한할 수 있는 TLS 종단 프록시로 최소 버전 검사를 확인한다.
  const plainForTls = await TestServer.start(t, { tcp: { enabled: true, host: '127.0.0.1' }, udp: { enabled: false } });
  const startTerminator = async (minVersion, maxVersion) => {
    const terminator = tls.createServer({
      key: fs.readFileSync(certs.serverKey), cert: fs.readFileSync(certs.serverCert),
      minVersion, maxVersion, ciphers: 'DEFAULT:@SECLEVEL=0',
    }, tlsSocket => {
      const upstream = net.connect(plainForTls.port, '127.0.0.1');
      tlsSocket.on('error', () => {});
      upstream.on('error', () => {});
      tlsSocket.pipe(upstream);
      upstream.pipe(tlsSocket);
    });
    await new Promise((resolve, reject) => { terminator.once('error', reject); terminator.listen(0, '127.0.0.1', resolve); });
    t.after(() => new Promise(resolve => terminator.close(resolve)));
    return terminator.address().port;
  };
  {
    const tls12Port = await startTerminator('TLSv1.2', 'TLSv1.2');
    const ok = await run(dmCases, [String(tls12Port), 'simple'], {
      env: { ...odbc.env, ...extraBase, HWDB_TEST_CONNECTION_EXTRA: `SSL=true;SSLCA=${certs.caCert};` },
    });
    assert.equal(ok.status, 0, ok.stdout + ok.stderr);
    const refused = await run(dmCases, [String(tls12Port), 'simple'], {
      env: { ...odbc.env, ...extraBase, HWDB_TEST_CONNECTION_EXTRA: `SSL=true;SSLCA=${certs.caCert};SSLMinVersion=TLSv1.3;` },
    });
    assert.notEqual(refused.status, 0);
    assert.match(refused.stdout, /CONNECT_STATE=08001 NATIVE=8007/);
  }
  {
    const legacyPort = await startTerminator('TLSv1', 'TLSv1');
    const ok = await run(dmCases, [String(legacyPort), 'simple'], {
      env: { ...odbc.env, ...extraBase, HWDB_TEST_CONNECTION_EXTRA: `SSL=true;SSLCA=${certs.caCert};SSLMinVersion=TLSv1;` },
    });
    assert.equal(ok.status, 0, ok.stdout + ok.stderr);
    assert.match(ok.stderr, /minimum version lowered to TLSv1/);
    const refused = await run(dmCases, [String(legacyPort), 'simple'], {
      env: { ...odbc.env, ...extraBase, HWDB_TEST_CONNECTION_EXTRA: `SSL=true;SSLCA=${certs.caCert};` },
    });
    assert.notEqual(refused.status, 0);
    assert.match(refused.stdout, /CONNECT_STATE=08001 NATIVE=8007/);
  }
});

/**
 * UDP 프록시를 띄우고 데이터그램에 유실·중복·지연을 일부 주입한다.
 * @param {object} t node:test 시험 컨텍스트
 * @param {number} targetPort 실제 서버 UDP 포트
 * @returns {Promise<{port:number, resetBudget:function():void}>} 프록시 포트와 예산 초기화 함수
 */
async function createUdpFaultProxy(t, targetPort) {
  const clientSide = dgram.createSocket('udp4');
  const serverSide = dgram.createSocket('udp4');
  await new Promise(resolve => clientSide.bind(0, '127.0.0.1', resolve));
  await new Promise(resolve => serverSide.bind(0, '127.0.0.1', resolve));
  t.after(() => { try { clientSide.close(); } catch {} try { serverSide.close(); } catch {} });
  const proxyPort = clientSide.address().port;
  let clientAddress = null;
  const budgets = { drop: 3, duplicate: 3, delay: 3 };
  const dropped = new Set();
  const counts = { clientToServer: 0, serverToClient: 0 };
  const resetBudget = () => { budgets.drop = 3; budgets.duplicate = 3; budgets.delay = 3; dropped.clear(); };
  const forward = (socket, message, port, direction) => {
    const flags = message.length >= 4 ? message[3] : 0;
    const isData = (flags & 0x04) !== 0;
    if (isData) {
      counts[direction] += 1;
      const key = `${message[8]}:${message[9]}:${message[10]}:${message[11]}:${message[12]}:${message[13]}`;
      if (budgets.drop > 0 && counts[direction] % 4 === 2 && !dropped.has(key)) {
        dropped.add(key);
        budgets.drop -= 1;
        return;
      }
      const copies = budgets.duplicate > 0 && counts[direction] % 5 === 0 ? (budgets.duplicate -= 1, 2) : 1;
      const delay = budgets.delay > 0 && counts[direction] % 6 === 0 ? (budgets.delay -= 1, 30) : 0;
      for (let i = 0; i < copies; i += 1) {
        if (delay) setTimeout(() => socket.send(message, port, '127.0.0.1'), delay);
        else socket.send(message, port, '127.0.0.1');
      }
      return;
    }
    socket.send(message, port, '127.0.0.1');
  };
  clientSide.on('message', (message, rinfo) => {
    clientAddress = rinfo;
    forward(serverSide, message, targetPort, 'clientToServer');
  });
  serverSide.on('message', message => {
    if (!clientAddress) return;
    forward(clientSide, message, clientAddress.port, 'serverToClient');
  });
  return { port: proxyPort, resetBudget };
}

test('T-UDP 분할·유실·중복·순서 뒤바뀜·중복 실행 방지·세션 유지·실패 진단', { timeout: 120_000 }, async t => {
  const server = await TestServer.start(t, {
    tcp: { enabled: true, host: '127.0.0.1' },
    udp: { enabled: true, host: '127.0.0.1', maxPacketSize: 1200, sessionTimeoutMs: 5000 },
  });
  const odbc = makeOdbcEnv(t);
  const proxy = await createUdpFaultProxy(t, server.port);
  const udpEnv = { ...odbc.env, HWDB_TEST_CONNECTION_EXTRA: 'Transport=UDP;' };
  const big = await run(dmCases, [String(proxy.port), 'udp-big'], { env: udpEnv });
  assert.equal(big.status, 0, big.stdout + big.stderr);
  // 같은 프록시로 DDL·DML·조회를 수행해 재전송이 중복 반영되지 않음을 확인한다.
  proxy.resetBudget();
  const create = await run(dmCases, [String(proxy.port), 'exec'], { env: { ...udpEnv, HWDB_TEST_SQL: 'CREATE TABLE Q11_UDP (ID INTEGER PRIMARY KEY, TXT VARCHAR(50))' } });
  assert.equal(create.status, 0, create.stdout + create.stderr);
  proxy.resetBudget();
  const insert = await run(dmCases, [String(proxy.port), 'exec'], { env: { ...udpEnv, HWDB_TEST_SQL: "INSERT INTO Q11_UDP VALUES (1,'한글😀')" } });
  assert.equal(insert.status, 0, insert.stdout + insert.stderr);
  assert.match(insert.stdout, /AFFECTED=1/);
  proxy.resetBudget();
  const select = await run(dmCases, [String(proxy.port), 'exec'], { env: { ...udpEnv, HWDB_TEST_SQL: 'SELECT COUNT(*) FROM Q11_UDP' } });
  assert.equal(select.status, 0, select.stdout + select.stderr);
  assert.match(select.stdout, /ROW=1/);

  // 세션 시간 제한보다 오래 유휴 상태를 두어도 ping 으로 세션이 유지된다.
  const idleServer = await TestServer.start(t, {
    tcp: { enabled: false },
    udp: { enabled: true, host: '127.0.0.1', sessionTimeoutMs: 1500 },
  });
  const idle = await run(dmCases, [String(idleServer.port), 'udp-idle'], { env: udpEnv });
  assert.equal(idle.status, 0, idle.stdout + idle.stderr);
  assert.ok(idle.elapsed >= 2000, `idle elapsed=${idle.elapsed}`);

  // UDP 포트에 아무도 없으면 재시도 한도 전에 도달 불가로 명확히 실패한다.
  const probeSocket = dgram.createSocket('udp4');
  await new Promise(resolve => probeSocket.bind(0, '127.0.0.1', resolve));
  const deadPort = probeSocket.address().port;
  await new Promise(resolve => probeSocket.close(resolve));
  const unreachable = await run(dmCases, [String(deadPort), 'simple'], { env: udpEnv, timeout: 20_000 });
  assert.notEqual(unreachable.status, 0);
  assert.match(unreachable.stdout, /CONNECT_STATE=08006/);
});

test('T-INSTALL Setup·odbcinst·DSN 등록·isql/iusql·제거', { timeout: 120_000 }, async t => {
  const server = await TestServer.start(t, { tcp: { enabled: true, host: '127.0.0.1' }, udp: { enabled: false } });
  const odbc = makeOdbcEnv(t);
  // odbcinst 설치 경로를 시험하므로 드라이버 등록은 빈 파일에서 시작한다.
  fs.writeFileSync(odbc.odbcinstIni, '', 'utf8');
  // Setup 라이브러리 직접 시험
  const setup = await run(setupProbe, [setupLibrary], { env: odbc.env });
  assert.equal(setup.status, 0, setup.stdout + setup.stderr);
  assert.match(setup.stdout, /SETUP ConfigDSN/);
  // odbcinst 로 드라이버와 DSN 을 격리된 ODBCSYSINI/ODBCINI 에 등록한다.
  const driverTemplate = path.join(odbc.root, 'driver.ini');
  fs.writeFileSync(driverTemplate, [
    '[HelloWorldDB ODBC Driver]',
    'Description=HelloWorldDB ODBC Driver',
    `Driver=${driverLibrary}`,
    `Setup=${setupLibrary}`,
    'DriverODBCVer=03.80',
    '',
  ].join('\n'));
  let r = await run(odbcinstPath, ['-i', '-d', '-f', driverTemplate], { env: odbc.env });
  assert.equal(r.status, 0, r.stdout + r.stderr);
  const installed = fs.readFileSync(odbc.odbcinstIni, 'utf8');
  assert.match(installed, /\[HelloWorldDB ODBC Driver\]/);
  assert.ok(installed.includes(`Driver=${driverLibrary}`), installed);
  assert.ok(installed.includes(`Setup=${setupLibrary}`), installed);
  r = await run(odbcinstPath, ['-q', '-d'], { env: odbc.env });
  assert.equal(r.status, 0, r.stdout + r.stderr);
  assert.match(r.stdout, /HelloWorldDB ODBC Driver/);
  const dsnName = 'hwdb_cli';
  const dsnTemplate = path.join(odbc.root, 'dsn.ini');
  fs.writeFileSync(dsnTemplate, [
    `[${dsnName}]`,
    'Driver=HelloWorldDB ODBC Driver',
    'Server=127.0.0.1',
    `Port=${server.port}`,
    'UID=SYSTEM',
    'Tablespace=SYSTEM',
    '',
  ].join('\n'));
  r = await run(odbcinstPath, ['-i', '-s', '-f', dsnTemplate, '-n', dsnName], { env: odbc.env });
  assert.equal(r.status, 0, r.stdout + r.stderr);
  assert.match(fs.readFileSync(odbc.odbcini, 'utf8'), new RegExp(`\\[${dsnName}\\]`));
  r = await run(odbcinstPath, ['-q', '-s'], { env: odbc.env });
  assert.equal(r.status, 0, r.stdout + r.stderr);
  assert.match(r.stdout, /hwdb_cli/);

  if (isqlPath) {
    const result = await run(isqlPath, ['-v', dsnName, 'SYSTEM', 'HelloWorldDB'], {
      env: odbc.env,
      stdin: `SELECT 'Hello World' AS MSG;\n`,
    });
    assert.equal(result.status, 0, result.stdout + result.stderr);
    assert.match(result.stdout, /Hello World/);
    assert.match(result.stdout, /1 rows fetched/);
  }
  if (iusqlPath) {
    const result = await run(iusqlPath, ['-v', dsnName, 'SYSTEM', 'HelloWorldDB'], {
      env: odbc.env,
      stdin: `SELECT '한글😀' AS MSG;\n`,
    });
    assert.equal(result.status, 0, result.stdout + result.stderr);
    assert.match(result.stdout, /한글😀/);
    assert.match(result.stdout, /1 rows fetched/);
  }
  // TLS DSN 을 isql/iusql 로도 확인한다.
  const certs = makeCertificates(t);
  const tlsServer = await TestServer.start(t, {
    tcp: { enabled: true, host: '127.0.0.1', ssl: { certPath: certs.serverCert, keyPath: certs.serverKey, minVersion: 'TLSv1.2' } },
    udp: { enabled: false },
  });
  const tlsDsn = 'hwdb_tls_cli';
  fs.appendFileSync(odbc.odbcini, [
    '',
    `[${tlsDsn}]`,
    'Driver=HelloWorldDB ODBC Driver',
    'Server=127.0.0.1',
    `Port=${tlsServer.port}`,
    'UID=SYSTEM',
    'Tablespace=SYSTEM',
    'SSL=true',
    `SSLCA=${certs.caCert}`,
    '',
  ].join('\n'), 'utf8');
  for (const [tool, sql] of [[isqlPath, "SELECT 'TLS' AS M;\n"], [iusqlPath, "SELECT '보안' AS M;\n"]]) {
    if (!tool) continue;
    const result = await run(tool, ['-v', tlsDsn, 'SYSTEM', 'HelloWorldDB'], { env: odbc.env, stdin: sql });
    assert.equal(result.status, 0, result.stdout + result.stderr);
    assert.match(result.stdout, /1 rows fetched/);
  }
  // 제거 후 잔여 DSN·드라이버 등록이 없어야 한다.
  for (const [args, file, pattern] of [
    [['-u', '-s', '-n', dsnName], odbc.odbcini, /hwdb_cli/],
    [['-u', '-s', '-n', tlsDsn], odbc.odbcini, /hwdb_tls_cli/],
    [['-u', '-d', '-n', 'HelloWorldDB ODBC Driver'], odbc.odbcinstIni, /HelloWorldDB ODBC Driver/],
  ]) {
    const removed = await run(odbcinstPath, args, { env: odbc.env });
    assert.equal(removed.status, 0, removed.stdout + removed.stderr);
    const content = fs.existsSync(file) ? fs.readFileSync(file, 'utf8') : '';
    assert.doesNotMatch(content, pattern);
  }
});

test('T-CONNECT 원격 CONNECT 권한 거부와 루프백 예외', { timeout: 120_000 }, async t => {
  const remote = Object.values(os.networkInterfaces()).flat().find(address => address && address.family === 'IPv4' && !address.internal);
  if (!remote) {
    t.skip('비루프백 IPv4 주소가 없는 환경이다.');
    return;
  }
  const server = await TestServer.start(t, { tcp: { enabled: true, host: '0.0.0.0' }, udp: { enabled: false } });
  const odbc = makeOdbcEnv(t);
  const create = await run(dmCases, [String(server.port), 'exec'], {
    env: { ...odbc.env, HWDB_TEST_SQL: "CREATE USER RMT_USER IDENTIFIED BY 'RemotePass1' DEFAULT TABLESPACE SYSTEM" },
  });
  assert.equal(create.status, 0, create.stdout + create.stderr);
  const remoteEnv = { ...odbc.env, HWDB_TEST_SERVER: remote.address, HWDB_TEST_UID: 'RMT_USER', HWDB_TEST_PWD: 'RemotePass1' };
  const rejected = await run(dmCases, [String(server.port), 'simple'], { env: remoteEnv });
  assert.notEqual(rejected.status, 0);
  assert.match(rejected.stdout, /CONNECT_STATE=28000 NATIVE=7006/);
  // 루프백 주소는 CONNECT 없이도 로컬 접속으로 허용한다.
  const local = await run(dmCases, [String(server.port), 'simple'], {
    env: { ...remoteEnv, HWDB_TEST_SERVER: '127.0.0.1' },
  });
  assert.equal(local.status, 0, local.stdout + local.stderr);
  const grant = await run(dmCases, [String(server.port), 'exec'], {
    env: { ...odbc.env, HWDB_TEST_SQL: 'GRANT CONNECT TO RMT_USER' },
  });
  assert.equal(grant.status, 0, grant.stdout + grant.stderr);
  const allowed = await run(dmCases, [String(server.port), 'simple'], { env: remoteEnv });
  assert.equal(allowed.status, 0, allowed.stdout + allowed.stderr);
});

test('T-CONFORM 10 세션 동시성과 maxConnections 거절', { timeout: 180_000 }, async t => {
  const server = await TestServer.start(t, { tcp: { enabled: true, host: '127.0.0.1' }, udp: { enabled: false } });
  const odbc = makeOdbcEnv(t);
  const result = await run(dmCases, [String(server.port), 'concurrency'], { env: odbc.env });
  assert.equal(result.status, 0, result.stdout + result.stderr);
  assert.match(result.stdout, /CONCURRENCY 10 sessions PASS/);
});

test('T-INSTALL 설치·제거 스크립트와 tar.gz/.deb 패키지', { timeout: 120_000 }, async t => {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'hwdb-install-'));
  t.after(() => fs.rmSync(dir, { recursive: true, force: true }));
  const prefix = path.join(dir, 'prefix');
  const libdir = path.join(prefix, 'lib', 'odbc');
  const installed = await run('bash', [path.join(projectRoot, 'scripts/install.sh'), '--prefix', prefix, '--libdir', libdir, '--preset', 'dev']);
  assert.equal(installed.status, 0, installed.stdout + installed.stderr);
  assert.ok(fs.lstatSync(path.join(libdir, 'libhwdbodbc.so')).isSymbolicLink(), 'driver soname symlink');
  assert.ok(fs.lstatSync(path.join(libdir, 'libhwdbodbcs.so')).isSymbolicLink(), 'setup soname symlink');
  const docIni = fs.readFileSync(path.join(prefix, 'share/doc/helloworlddb-odbc/odbcinst.ini.example'), 'utf8');
  assert.ok(docIni.includes(`Driver=${libdir}/libhwdbodbc.so`));
  assert.match(fs.readFileSync(path.join(prefix, 'share/doc/helloworlddb-odbc/odbc.ini.example'), 'utf8'), /SSLCA=/);
  const removed = await run('bash', [path.join(projectRoot, 'scripts/uninstall.sh'), '--prefix', prefix, '--libdir', libdir]);
  assert.equal(removed.status, 0, removed.stdout + removed.stderr);
  assert.equal(fs.readdirSync(libdir).length, 0, 'all installed libraries removed');
  assert.ok(!fs.existsSync(path.join(prefix, 'share/doc/helloworlddb-odbc')), 'installed docs removed');

  const output = path.join(dir, 'dist');
  fs.mkdirSync(output);
  const packaged = await run('bash', [path.join(projectRoot, 'scripts/package.sh'), '--preset', 'dev', '--output', output]);
  assert.equal(packaged.status, 0, packaged.stdout + packaged.stderr);
  const files = fs.readdirSync(output);
  const tarball = files.find(name => name.endsWith('.tar.gz'));
  assert.ok(tarball, 'tar.gz package exists');
  assert.ok(files.includes('SHA256SUMS'), 'checksum list exists');
  const checksum = await run('sha256sum', ['-c', 'SHA256SUMS'], { env: { ...process.env }, cwd: output });
  assert.equal(checksum.status, 0, checksum.stdout + checksum.stderr);
  const listing = spawnSync('tar', ['-tzf', path.join(output, tarball)], { encoding: 'utf8' });
  assert.equal(listing.status, 0, listing.stderr);
  assert.match(listing.stdout, /lib\/odbc\/libhwdbodbc\.so/);
  assert.match(listing.stdout, /lib\/odbc\/odbcinst\.ini\.example/);
  const deb = files.find(name => name.endsWith('.deb'));
  if (spawnSync('dpkg-deb', ['--version']).status === 0) {
    assert.ok(deb, 'deb package exists when dpkg-deb is available');
    const info = spawnSync('dpkg-deb', ['-I', path.join(output, deb)], { encoding: 'utf8' });
    assert.equal(info.status, 0, info.stderr);
    assert.match(info.stdout, /Package: helloworlddb-odbc/);
    assert.match(info.stdout, /Version: 0\.1\.0/);
  }
});
