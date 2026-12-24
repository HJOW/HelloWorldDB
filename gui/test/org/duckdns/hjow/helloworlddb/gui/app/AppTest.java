package org.duckdns.hjow.helloworlddb.gui.app;

import static org.duckdns.hjow.helloworlddb.gui.Check.same;
import static org.duckdns.hjow.helloworlddb.gui.Check.test;
import static org.duckdns.hjow.helloworlddb.gui.Check.yes;

import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.Paths;
import java.util.Arrays;
import java.util.Collections;
import java.util.Locale;
import java.util.Properties;
import java.util.TreeSet;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.regex.Matcher;
import java.util.regex.Pattern;
import javax.swing.SwingUtilities;

public final class AppTest {
    private AppTest() {
    }

    public static void run() {
        test("운영체제별 저장 위치", () -> {
            same(Paths.get("X", "HelloWorldDB", "gui"), AppPaths.resolve(null, "Windows 10", "U", Collections.singletonMap("APPDATA", "X")));
            same(Paths.get("U", "AppData", "Roaming", "HelloWorldDB", "gui"), AppPaths.resolve("  ", "Windows 10", "U", Collections.<String, String>emptyMap()));
            same(Paths.get("U", ".config", "helloworlddb-gui"), AppPaths.resolve(null, "Linux", "U", Collections.<String, String>emptyMap()));
            same(Paths.get("C", "helloworlddb-gui"), AppPaths.resolve(null, "Linux", "U", Collections.singletonMap("XDG_CONFIG_HOME", "C")));
            same(Paths.get("U", "Library", "Application Support", "HelloWorldDB", "gui"), AppPaths.resolve(null, "Mac OS X", "U", Collections.<String, String>emptyMap()));
            same(Paths.get("O"), AppPaths.resolve("O", "Linux", "U", Collections.<String, String>emptyMap()));
        });
        test("비밀번호 가리기", () -> {
            for (String sql : Arrays.asList("CREATE USER U IDENTIFIED BY 'p''w; x' DEFAULT TABLESPACE T", "alter user u identified /* c */ by -- d\n 'p''w; x'",
                    "ALTER USER U IDENTIFIED BY \"p''w; x\"", "ALTER USER U IDENTIFIED BY 'p''w; x")) {
                String result = AppLog.sanitize(sql);
                yes(!result.contains("w; x") && result.contains("***"), result);
            }
            same("CREATE USER U IDENTIFIED BY '***' DEFAULT TABLESPACE T", AppLog.sanitize("CREATE USER U IDENTIFIED BY 'a' DEFAULT TABLESPACE T"));
            same("url?user=a&password=***&ssl=true", AppLog.sanitize("url?user=a&password=b c&ssl=true"));
            same("SELECT 'IDENTIFIED'", AppLog.sanitize("SELECT 'IDENTIFIED'"));
        });
        test("아주 긴 비밀번호도 스택을 넘기지 않고 가린다", () -> {
            char[] body = new char[400000];
            Arrays.fill(body, '\'');
            String quotes = new String(body); // 짝수 개이므로 모두 따옴표 이스케이프이다.
            same("IDENTIFIED BY '***' X", AppLog.sanitize("IDENTIFIED BY '" + quotes + "' X"));
            same("IDENTIFIED BY '***'", AppLog.sanitize("IDENTIFIED BY '" + quotes.replace('\'', 'a')));
        });
        test("설정 저장과 다시 읽기", () -> {
            Path file = directory().resolve("하위/settings.properties");
            Settings settings = Settings.load(file);
            same(7, settings.getInt("n", 7));
            settings.set("name", "한글 = 값\\");
            settings.set("n", 3);
            settings.set("gone", 1);
            settings.set("gone", null);
            settings.save();
            settings.save(); // 있는 파일을 바꾸는 경로
            Settings again = Settings.load(file);
            same("한글 = 값\\", again.get("name", null));
            same(3, again.getInt("n", 0));
            same(null, again.get("gone", null));
            again.set("n", "x");
            same(9, again.getInt("n", 9));
            same(1, file.getParent().toFile().list().length); // 임시 파일이 남지 않는다.
        });
        test("깨진 설정은 보관하고 기본값으로 시작", () -> {
            for (byte[] broken : Arrays.asList(new byte[] {'a', '=', (byte) 0xff}, "a=1\nb=\\u12".getBytes(StandardCharsets.UTF_8))) {
                Path file = directory().resolve("settings.properties");
                Files.write(file, broken);
                same("d", Settings.load(file).get("a", "d"));
                yes(Files.exists(file.resolveSibling("settings.properties.bad")) && !Files.exists(file), "깨진 파일을 보관하지 않았다");
            }
        });
        test("한국어와 영어 문구의 키와 자리가 같다", () -> {
            Properties english = Messages.read("en");
            Properties korean = Messages.read("ko");
            same(new TreeSet<String>(english.stringPropertyNames()), new TreeSet<String>(korean.stringPropertyNames()));
            for (String key : english.stringPropertyNames()) same(slots(english.getProperty(key)), slots(korean.getProperty(key)));
        });
        test("언어 선택", () -> {
            same("ko", Messages.select(null, Locale.KOREA));
            same("파일", Messages.text("menu.file"));
            same("en", Messages.select(null, Locale.FRANCE));
            same("en", Messages.select("en", Locale.KOREA));
            same("File", Messages.text("menu.file"));
            same("ko", Messages.select("ko", Locale.US));
            same("ko", Messages.select("xx", Locale.KOREA));
            same("줄 {1}, 칸 $2", Messages.text("status.caret", "{1}", "$2"));
            same("no.such.key", Messages.text("no.such.key"));
        });
        test("로그는 UTF-8로 남고 비밀번호와 예외 메시지를 가린다", () -> {
            Path directory = directory().resolve("100% 로그");
            AppLog.open(directory);
            AppLog.info("안녕");
            AppLog.error("실패", new IllegalStateException("ALTER USER A IDENTIFIED BY 'secret'"));
            AppLog.close();
            String text = new String(Files.readAllBytes(directory.resolve("gui-0.0.log")), StandardCharsets.UTF_8);
            yes(text.contains("[INFO] 안녕") && text.contains("IllegalStateException") && text.contains("AppTest"), text);
            yes(!text.contains("secret"), "로그에 비밀번호가 남았다");
        });
        test("로그 디렉토리를 만들 수 없어도 계속 실행", () -> {
            Path file = directory().resolve("file");
            Files.write(file, new byte[0]);
            AppLog.open(file.resolve("logs"));
            AppLog.info("버려지는 기록");
            AppLog.close();
        });
        test("처리되지 않은 예외는 겹치지 않게 한 번에 하나만 알린다", () -> {
            AtomicInteger shown = new AtomicInteger();
            CountDownLatch entered = new CountDownLatch(1);
            CountDownLatch release = new CountDownLatch(1);
            CrashHandler handler = new CrashHandler(error -> {
                shown.incrementAndGet();
                entered.countDown();
                try {
                    release.await();
                } catch (InterruptedException interrupted) {
                    throw new IllegalStateException(interrupted);
                }
            });
            handler.uncaughtException(Thread.currentThread(), new Error("1"));
            entered.await();
            handler.uncaughtException(Thread.currentThread(), new Error("2"));
            release.countDown();
            SwingUtilities.invokeAndWait(() -> { });
            same(1, shown.get());
            handler.uncaughtException(Thread.currentThread(), new Error("3"));
            SwingUtilities.invokeAndWait(() -> { });
            same(2, shown.get());
        });
    }

    private static Path directory() throws java.io.IOException {
        return Files.createTempDirectory(Paths.get(System.getProperty("hwdb.gui.home")), "unit");
    }

    private static TreeSet<String> slots(String text) {
        TreeSet<String> result = new TreeSet<String>();
        Matcher matcher = Pattern.compile("\\{\\d+\\}").matcher(text);
        while (matcher.find()) result.add(matcher.group());
        return result;
    }
}
