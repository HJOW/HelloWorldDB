// 자바 8로 만든 배포 JAR 하나를 자바 8과 상위 버전에서 시험한다. 창 시험은 실제 데스크톱에 창을 잠깐 띄운다.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { execFile } from 'node:child_process';
import { build, compile, files, tool, BUILD, JAR, JAVA8, ROOT, VERSION } from './build.mjs';

/** 실행하고 출력을 모두 돌려준다. 멈춘 창이 오래 남지 않도록 제한 시간을 짧게 둔다. */
function execute(exe, args, cwd) {
  return new Promise((resolve, reject) => execFile(exe, args, { cwd, encoding: 'utf8', timeout: 45000, windowsHide: false },
    (error, stdout, stderr) => error ? reject(new Error(`명령 실패(${error.killed ? '시간 초과' : error.code}): ${exe} ${args.at(-1)}\n${stdout}${stderr}`)) : resolve(stdout + stderr)));
}

async function testRuntime(major, home, { directory, jar, screens, cp }) {
  const log = []; let total = 0;
  const java = args => execute(tool(home, 'java'), ['-Dsun.stdout.encoding=UTF-8', '-Dstdout.encoding=UTF-8',
    '-Dsun.stderr.encoding=UTF-8', '-Dstderr.encoding=UTF-8', '-Duser.language=ko', '-Duser.country=KR', ...args], directory);
  const count = output => { log.push(output.trimEnd()); const n = Number(/PASSED (\d+)/.exec(output)?.[1]); assert.ok(n > 0, output); total += n; };

  const version = await java(['-version']);
  assert.match(version, new RegExp(`version "${major === 8 ? '1\\.8' : major}[."]`));
  log.push(`== 자바 ${major}: ${version.split('\n')[0].trim()}`);
  assert.equal((await java(['-jar', jar, '--version'])).trim(), `HelloWorldDB GUI ${VERSION}`);

  const unit = path.join(directory, `unit-${major}`); fs.mkdirSync(unit);
  // 두 번 띄워 첫 실행이 저장한 창 상태로 다시 열리는지 본다. 두 번째는 200% 배율이다.
  const homeDir = path.join(directory, `설정 ${major}`);
  const windows = async () => {
    for (const [name, scale] of [['100', []], ['200', major === 8 ? ['-Dhwdb.gui.scale=2'] : ['-Dsun.java2d.uiScale=2']]]) {
      // 최소 너비(자바 8의 200%에서 960픽셀)보다 크고 화면보다 작은 값이다. 설정에는 96 DPI 기준으로 남는다.
      // 첫 실행은 기본값인 Nimbus로 떠야 하고, 두 번째는 첫 실행이 저장한 Metal로 떠야 한다.
      const looks = name === '100' ? ['Nimbus', 'Metal'] : ['Metal', 'Nimbus'];
      const own = major === 8 && name === '200';
      const width = own ? 1000 : 900;
      count(await java([...scale, `-Dhwdb.gui.home=${homeDir}`, '-cp', cp, 'org.duckdns.hjow.helloworlddb.gui.WindowTest',
        path.join(screens, `java${major}-${name}.png`), String(width), ...looks]));
      assert.match(fs.readFileSync(path.join(homeDir, 'settings.properties'), 'utf8'), looks[1] === 'Metal' ? /^lookAndFeel=.*MetalLookAndFeel$/m : /^lookAndFeel=.*NimbusLookAndFeel$/m);
      const settings = fs.readFileSync(path.join(homeDir, 'settings.properties'), 'utf8');
      assert.match(settings, new RegExp(`^window\\.width=${own ? width / 2 : width}$`, 'm'));
      const divider = Number(/^divider\.results=(\d+)$/m.exec(settings)[1]);
      assert.ok(Math.abs(divider - 600) <= 20, `결과 영역의 비율이 바뀌었다: ${divider}`);
      assert.match(settings, /^window\.maximized=true$/m);
    }
  };
  await Promise.all([java([`-Dhwdb.gui.home=${unit}`, '-cp', cp, 'org.duckdns.hjow.helloworlddb.gui.UnitTest']).then(count), windows()]);

  const text = fs.readFileSync(path.join(homeDir, 'logs/gui-0.0.log'), 'utf8');
  assert.equal(text.match(/\[INFO\] Exited\./g).length, 2);
  assert.match(text, /시험 예외/); assert.doesNotMatch(text, /secret/);
  assert.equal(text.match(/\[SEVERE\]/g).length, 2, '시험이 일부러 낸 예외 말고 다른 오류가 있다:\n' + text);
  return { log: log.join('\n'), count: total };
}

const candidates = {
  17: process.env.HWDB_JAVA17_HOME || 'C:/Program Files/Java/jdk-17.0.21.1+2',
  21: process.env.HWDB_JAVA21_HOME || 'C:/Program Files/Eclipse Adoptium/jdk-21.0.12.101-hotspot',
  25: process.env.HWDB_JAVA25_HOME || 'C:/Program Files/Java/zuu25',
};
const runtimes = [[8, JAVA8]];
for (const [major, home] of Object.entries(candidates)) {
  if (fs.existsSync(tool(home, 'java'))) runtimes.push([Number(major), home]);
  else console.log(`자바 ${major} 없음: 시험하지 않는다 (${home})`);
}
assert.ok(runtimes.length > 1, '자바 9 이상 런타임이 하나는 있어야 한다. HWDB_JAVA17_HOME 등을 지정한다.');

build();
// 배포물만 다른 디렉토리로 복사해 저장소 경로에 기대지 않는지 함께 확인한다.
const directory = fs.mkdtempSync(path.join(os.tmpdir(), 'hwdb-gui-test-'));
let total = 0;
try {
  const jar = path.join(directory, '배포 본', path.basename(JAR));
  fs.cpSync(path.dirname(JAR), path.dirname(jar), { recursive: true });
  const classes = path.join(BUILD, 'test-classes');
  compile(files(path.join(ROOT, 'test')), classes, JAR + path.delimiter + path.join(path.dirname(JAR), 'lib', '*'));
  const screens = path.join(BUILD, 'screens'); fs.mkdirSync(screens, { recursive: true });
  const cp = [jar, classes].join(path.delimiter);

  // 런타임끼리는 서로 기대는 것이 없으므로 동시에 시험한다. 한 런타임 안의 창 시험 두 번은 순서가 있다.
  const results = await Promise.allSettled(runtimes.map(([major, home]) => testRuntime(major, home, { directory, jar, screens, cp })));
  for (const result of results) {
    if (result.status === 'fulfilled') { console.log(result.value.log); total += result.value.count; }
    else { console.error(result.reason); process.exitCode = 1; }
  }
  assert.ok(!process.exitCode, '실패한 런타임이 있다.');
  console.log(`전체 ${total}개 통과. 자바 ${runtimes.map(r => r[0]).join('·')}. 화면은 ${screens}에 있다.`);
} finally {
  const absolute = path.resolve(directory);
  assert.equal(path.dirname(absolute), path.resolve(os.tmpdir()));
  fs.rmSync(absolute, { recursive: true, force: true, maxRetries: 10, retryDelay: 100 });
}
