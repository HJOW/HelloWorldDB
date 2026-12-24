package org.duckdns.hjow.helloworlddb.gui.app;

import java.io.IOException;
import java.io.Reader;
import java.io.Writer;
import java.nio.charset.CharacterCodingException;
import java.nio.charset.StandardCharsets;
import java.nio.file.AtomicMoveNotSupportedException;
import java.nio.file.Files;
import java.nio.file.NoSuchFileException;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.util.Properties;

/** UTF-8 속성 파일에 두는 화면 설정이다. 비밀번호는 여기에 저장하지 않는다. */
public final class Settings {
    private final Path file;
    private final Properties values = new Properties();

    private Settings(Path file) {
        this.file = file;
    }

    /** 설정을 읽는다. 없거나 읽을 수 없으면 기본값으로 시작하고, 내용이 깨진 파일은 .bad로 남겨 둔다. */
    public static Settings load(Path file) {
        Settings settings = new Settings(file);
        try (Reader reader = Files.newBufferedReader(file, StandardCharsets.UTF_8)) {
            settings.values.load(reader);
        } catch (NoSuchFileException error) {
            // 처음 실행한 경우이다.
        } catch (CharacterCodingException | IllegalArgumentException error) {
            settings.values.clear();
            AppLog.warn("The settings file is damaged. Default settings are used.", error);
            try {
                Files.move(file, file.resolveSibling(file.getFileName() + ".bad"), StandardCopyOption.REPLACE_EXISTING);
            } catch (IOException moveError) {
                AppLog.warn("Cannot keep a copy of the damaged settings file.", moveError);
            }
        } catch (IOException error) {
            AppLog.warn("Cannot read the settings file. Default settings are used.", error);
        }
        return settings;
    }

    public synchronized String get(String key, String fallback) {
        return values.getProperty(key, fallback);
    }

    public synchronized int getInt(String key, int fallback) {
        String value = values.getProperty(key);
        if (value == null) return fallback;
        try {
            return Integer.parseInt(value.trim());
        } catch (NumberFormatException error) {
            return fallback;
        }
    }

    public synchronized boolean getBoolean(String key, boolean fallback) {
        String value = values.getProperty(key);
        return value == null ? fallback : Boolean.parseBoolean(value.trim());
    }

    /** 값을 바꾼다. null이면 지워서 기본값으로 되돌린다. */
    public synchronized void set(String key, Object value) {
        if (value == null) values.remove(key);
        else values.setProperty(key, String.valueOf(value));
    }

    /** 임시 파일에 다 쓴 뒤 바꿔치기하여, 저장 중에 끝나도 기존 설정이 깨지지 않게 한다. */
    public synchronized void save() throws IOException {
        Files.createDirectories(file.getParent());
        Path temporary = Files.createTempFile(file.getParent(), "settings", ".tmp");
        try {
            try (Writer writer = Files.newBufferedWriter(temporary, StandardCharsets.UTF_8)) {
                values.store(writer, null);
            }
            try {
                Files.move(temporary, file, StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING);
            } catch (AtomicMoveNotSupportedException error) {
                Files.move(temporary, file, StandardCopyOption.REPLACE_EXISTING);
            }
        } finally {
            Files.deleteIfExists(temporary);
        }
    }
}
