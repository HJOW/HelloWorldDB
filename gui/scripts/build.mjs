// 실제 JDK 8로 GUI를 컴파일하고 실행 가능한 JAR과 lib/을 만든다. Node.js는 빌드를 조정할 뿐 실행에는 필요 없다.
import crypto from 'node:crypto';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';
import { build as buildDriver, files, run, tool, JAR as DRIVER_JAR, JAVA8 } from '../../jdbc8/scripts/build.mjs';

export { files, run, tool, JAVA8 };
export const ROOT = fileURLToPath(new URL('../', import.meta.url));
export const BUILD = path.join(ROOT, 'build');
export const DIST = path.join(ROOT, 'dist');
export const VERSION = JSON.parse(fs.readFileSync(path.join(ROOT, 'package.json'), 'utf8')).version;
export const JAR = path.join(DIST, `org.duckdns.hjow.helloworlddb.gui-${VERSION}.jar`);
export const MAIN = 'org.duckdns.hjow.helloworlddb.gui.Main';

// 저장소에 넣어 둔 외부 JAR이다. 버전을 올릴 때 해시도 함께 바꾼다.
const SYNTAXPANE = path.join(ROOT, 'lib/syntaxpane-1.2.3.jar');
const SYNTAXPANE_SHA256 = '732942e174100da920286359a14ab8da57e17d83d0c5ebf7ebb7cf13438f879e';

/** 경고를 오류로 다루어 컴파일한다. 부트 클래스가 JDK 8이므로 자바 8에 없는 API는 여기서 걸린다. */
export function compile(sources, output, classpath) {
  fs.mkdirSync(output, { recursive: true });
  const list = path.join(BUILD, 'sources.txt');
  fs.writeFileSync(list, sources.map(f => `"${f.replaceAll('\\', '/')}"`).join('\n'), 'utf8');
  return run(tool(JAVA8, 'javac'), ['-J-Dfile.encoding=UTF-8', '-encoding', 'UTF-8', '-source', '1.8', '-target', '1.8',
    '-Xlint:all', '-Werror', '-classpath', classpath, '-d', output, '@' + list]);
}

export function build() {
  const hash = crypto.createHash('sha256').update(fs.readFileSync(SYNTAXPANE)).digest('hex');
  if (hash !== SYNTAXPANE_SHA256) throw new Error(`SyntaxPane JAR의 해시가 다르다: ${hash}`);
  buildDriver(); // JDK 8 확인과 공유 프로토콜 일치 검사도 여기서 한다.
  for (const dir of [BUILD, DIST]) {
    if (path.dirname(dir) !== path.resolve(ROOT) || (fs.existsSync(dir) && fs.lstatSync(dir).isSymbolicLink())) throw new Error('잘못된 출력 경로');
    fs.rmSync(dir, { recursive: true, force: true }); fs.mkdirSync(dir);
  }
  const lib = path.join(DIST, 'lib'); fs.mkdirSync(lib);
  const libraries = [DRIVER_JAR, SYNTAXPANE];
  for (const jar of libraries) fs.copyFileSync(jar, path.join(lib, path.basename(jar)));
  fs.copyFileSync(path.join(ROOT, 'lib/syntaxpane-LICENSE.txt'), path.join(lib, 'syntaxpane-LICENSE.txt'));
  fs.copyFileSync(path.join(ROOT, '../LICENSE'), path.join(DIST, 'LICENSE'));

  const classes = path.join(BUILD, 'classes');
  compile(files(path.join(ROOT, 'src')), classes, SYNTAXPANE);
  // SyntaxPane 설정처럼 소스 옆에 둔 자원을 같은 자리에 넣는다.
  fs.cpSync(path.join(ROOT, 'src'), classes, { recursive: true, filter: f => !f.endsWith('.java') });
  fs.cpSync(path.join(ROOT, 'resources'), path.join(classes, 'org/duckdns/hjow/helloworlddb/gui/resources'), { recursive: true });
  fs.mkdirSync(path.join(classes, 'META-INF'), { recursive: true });
  fs.copyFileSync(path.join(ROOT, '../LICENSE'), path.join(classes, 'META-INF/LICENSE'));
  const manifest = path.join(BUILD, 'MANIFEST.MF');
  // 매니페스트 한 줄은 72바이트까지이므로 긴 값은 다음 줄에 공백 하나로 잇는다.
  const wrap = line => line.replace(/^(.{70})(.+)$/, (_, a, b) => a + '\r\n' + wrap(' ' + b));
  fs.writeFileSync(manifest, ['Manifest-Version: 1.0', `Main-Class: ${MAIN}`, `Class-Path: ${libraries.map(jar => `lib/${path.basename(jar)}`).join(' ')}`,
    'Implementation-Title: HelloWorldDB GUI', `Implementation-Version: ${VERSION}`].map(wrap).join('\r\n') + '\r\n\r\n');
  run(tool(JAVA8, 'jar'), ['cfm', JAR, manifest, '-C', classes, '.']);
  console.log(`빌드 완료: ${JAR}`);
}
if (process.argv[1] && import.meta.url === pathToFileURL(path.resolve(process.argv[1])).href) build();
