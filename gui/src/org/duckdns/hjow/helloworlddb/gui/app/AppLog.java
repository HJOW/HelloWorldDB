package org.duckdns.hjow.helloworlddb.gui.app;

import java.io.IOException;
import java.io.PrintWriter;
import java.io.StringWriter;
import java.nio.file.Files;
import java.nio.file.Path;
import java.text.SimpleDateFormat;
import java.util.Date;
import java.util.logging.FileHandler;
import java.util.logging.Formatter;
import java.util.logging.Handler;
import java.util.logging.Level;
import java.util.logging.LogRecord;
import java.util.logging.Logger;
import java.util.regex.Pattern;

/** 파일 로그이다. 기록하기 직전에 비밀번호로 보이는 값을 가린다. */
public final class AppLog {
    private static final Logger LOGGER = Logger.getLogger("org.duckdns.hjow.helloworlddb.gui");
    private static final int MAX_BYTES = 1024 * 1024;
    private static final int MAX_FILES = 3;

    /** SQL의 IDENTIFIED와 BY, 값 사이에 올 수 있는 공백과 주석이다. */
    private static final String GAP = "(?:\\s|/\\*[\\s\\S]*?\\*/|--[^\\r\\n]*(?:\\r?\\n|\\z))++";
    // 반복을 소유 한정자(*+)로 두어 아주 긴 SQL에서도 정규식이 스택을 쓰지 않게 한다. 닫히지 않은 따옴표는 끝까지 가린다.
    private static final Pattern SQL_PASSWORD = Pattern.compile(
            "IDENTIFIED" + GAP + "BY" + GAP + "(?:'(?:[^']++|'')*+(?:'|\\z)|\"(?:[^\"]++|\"\")*+(?:\"|\\z))",
            Pattern.CASE_INSENSITIVE);
    /** JDBC URL과 속성 목록의 비밀번호이다. 값의 끝을 확신할 수 없으므로 다음 URL 속성이나 줄 끝까지 가린다. */
    private static final Pattern PROPERTY_PASSWORD = Pattern.compile("(password\\s*=)[^&\\r\\n]*", Pattern.CASE_INSENSITIVE);

    private AppLog() {
    }

    /** 로그 파일을 연다. 열지 못해도 프로그램은 계속 실행할 수 있어야 하므로 표준 오류로만 알린다. */
    public static synchronized void open(Path directory) {
        close();
        LOGGER.setUseParentHandlers(false);
        LOGGER.setLevel(Level.INFO);
        try {
            Files.createDirectories(directory);
            // %u는 프로그램을 여러 개 띄웠을 때의 구분 번호, %g는 순환 번호이다. 경로의 %는 %%로 적어야 한다.
            String pattern = directory.toString().replace("%", "%%") + "/gui-%u.%g.log";
            FileHandler handler = new FileHandler(pattern, MAX_BYTES, MAX_FILES, true);
            handler.setEncoding("UTF-8");
            handler.setFormatter(new LineFormatter());
            LOGGER.addHandler(handler);
        } catch (IOException | SecurityException error) {
            System.err.println("Cannot open the log file: " + error);
        }
    }

    public static synchronized void close() {
        for (Handler handler : LOGGER.getHandlers()) {
            LOGGER.removeHandler(handler);
            handler.close();
        }
    }

    public static void info(String message) {
        LOGGER.log(Level.INFO, message);
    }

    public static void warn(String message, Throwable error) {
        LOGGER.log(Level.WARNING, message, error);
    }

    public static void error(String message, Throwable error) {
        LOGGER.log(Level.SEVERE, message, error);
    }

    /** 로그나 화면에 내기 전에 비밀번호를 가린다. */
    public static String sanitize(String text) {
        if (text == null) return "";
        String result = SQL_PASSWORD.matcher(text).replaceAll("IDENTIFIED BY '***'");
        return PROPERTY_PASSWORD.matcher(result).replaceAll("$1***");
    }

    private static final class LineFormatter extends Formatter {
        @Override
        public String format(LogRecord record) {
            StringBuilder line = new StringBuilder();
            // Formatter.format은 처리기의 잠금 안에서 불리지만 SimpleDateFormat은 공유하지 않는다.
            line.append(new SimpleDateFormat("yyyy-MM-dd'T'HH:mm:ss.SSSXXX").format(new Date(record.getMillis())));
            line.append(" [").append(record.getLevel().getName()).append("] ").append(record.getMessage());
            if (record.getThrown() != null) {
                StringWriter trace = new StringWriter();
                record.getThrown().printStackTrace(new PrintWriter(trace, true));
                line.append(System.lineSeparator()).append(trace.toString().trim());
            }
            return sanitize(line.toString()) + System.lineSeparator();
        }
    }
}
