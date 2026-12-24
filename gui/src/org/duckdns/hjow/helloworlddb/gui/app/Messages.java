package org.duckdns.hjow.helloworlddb.gui.app;

import java.io.IOException;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.nio.charset.StandardCharsets;
import java.util.Locale;
import java.util.Properties;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * 화면 문구 카탈로그이다. 언어를 더할 때는 messages_언어.properties를 넣고 LANGUAGES에 적는다.
 * DB 오류 메시지는 번역하지 않는다. (AGENTS.md 상세 14-2)
 * 자바 8의 ResourceBundle은 속성 파일을 ISO-8859-1로 읽으므로 UTF-8로 직접 읽는다.
 */
public final class Messages {
    private static final String DEFAULT_LANGUAGE = "en";
    private static final String[] LANGUAGES = {"en", "ko"};
    private static final Pattern PLACEHOLDER = Pattern.compile("\\{(\\d+)\\}");

    private static volatile Properties current = read(DEFAULT_LANGUAGE);

    private Messages() {
    }

    /** 설정한 언어, 시스템 언어, 영어 순서로 고른다. 고른 언어를 돌려준다. */
    public static String select(String configured, Locale system) {
        String language = supported(configured) ? configured : system.getLanguage();
        if (!supported(language)) language = DEFAULT_LANGUAGE;
        Properties merged = read(DEFAULT_LANGUAGE);
        merged.putAll(read(language));
        current = merged;
        return language;
    }

    private static boolean supported(String language) {
        for (String known : LANGUAGES) if (known.equals(language)) return true;
        return false;
    }

    /** 문구를 꺼내 {0}, {1} 자리를 채운다. 없는 키는 찾기 쉽도록 키를 그대로 보여 준다. */
    public static String text(String key, Object... arguments) {
        String pattern = current.getProperty(key, key);
        if (arguments.length == 0) return pattern;
        Matcher matcher = PLACEHOLDER.matcher(pattern);
        StringBuffer result = new StringBuffer();
        while (matcher.find()) {
            int index = Integer.parseInt(matcher.group(1));
            String value = index < arguments.length ? String.valueOf(arguments[index]) : matcher.group();
            matcher.appendReplacement(result, Matcher.quoteReplacement(value));
        }
        return matcher.appendTail(result).toString();
    }

    /** 카탈로그 하나를 읽는다. 시험에서 언어 사이의 키를 대조할 때도 쓴다. */
    static Properties read(String language) {
        String name = "/org/duckdns/hjow/helloworlddb/gui/resources/messages_" + language + ".properties";
        Properties catalog = new Properties();
        try (InputStream stream = Messages.class.getResourceAsStream(name)) {
            if (stream == null) throw new IllegalStateException("Missing message catalog: " + name);
            catalog.load(new InputStreamReader(stream, StandardCharsets.UTF_8));
        } catch (IOException error) {
            throw new IllegalStateException("Cannot read the message catalog: " + name, error);
        }
        return catalog;
    }
}
