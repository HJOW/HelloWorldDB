package org.duckdns.hjow.helloworlddb.gui.app;

import java.nio.file.Path;
import java.nio.file.Paths;
import java.util.Map;

/** 설정과 로그를 두는 사용자별 디렉토리를 정한다. */
public final class AppPaths {
    /** 저장 위치를 바꾸는 시스템 속성이다. 시험과 이동식 설치에 쓴다. */
    public static final String HOME_PROPERTY = "hwdb.gui.home";

    private final Path home;

    public AppPaths(Path home) {
        this.home = home.toAbsolutePath().normalize();
    }

    /** 현재 실행 환경의 위치를 정한다. */
    public static AppPaths detect() {
        return new AppPaths(resolve(System.getProperty(HOME_PROPERTY), System.getProperty("os.name", ""),
                System.getProperty("user.home", "."), System.getenv()));
    }

    /**
     * 운영체제의 관례에 맞는 위치를 고른다.
     * Windows는 %APPDATA%, macOS는 Library/Application Support, 그 외는 XDG_CONFIG_HOME(없으면 ~/.config)이다.
     */
    static Path resolve(String override, String osName, String userHome, Map<String, String> env) {
        if (override != null && !override.trim().isEmpty()) return Paths.get(override);
        String os = osName.toLowerCase(java.util.Locale.ROOT);
        if (os.startsWith("windows")) {
            String appData = env.get("APPDATA");
            Path base = blank(appData) ? Paths.get(userHome, "AppData", "Roaming") : Paths.get(appData);
            return base.resolve("HelloWorldDB").resolve("gui");
        }
        if (os.startsWith("mac")) return Paths.get(userHome, "Library", "Application Support", "HelloWorldDB", "gui");
        String xdg = env.get("XDG_CONFIG_HOME");
        Path base = blank(xdg) ? Paths.get(userHome, ".config") : Paths.get(xdg);
        return base.resolve("helloworlddb-gui");
    }

    private static boolean blank(String value) {
        return value == null || value.trim().isEmpty();
    }

    public Path home() {
        return home;
    }

    public Path settingsFile() {
        return home.resolve("settings.properties");
    }

    public Path logDirectory() {
        return home.resolve("logs");
    }
}
