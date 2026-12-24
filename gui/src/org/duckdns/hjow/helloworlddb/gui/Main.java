package org.duckdns.hjow.helloworlddb.gui;

import java.awt.GraphicsEnvironment;
import java.io.IOException;
import java.util.Locale;
import javax.swing.JOptionPane;
import javax.swing.SwingUtilities;
import org.duckdns.hjow.helloworlddb.gui.app.AppLog;
import org.duckdns.hjow.helloworlddb.gui.app.AppPaths;
import org.duckdns.hjow.helloworlddb.gui.app.CrashHandler;
import org.duckdns.hjow.helloworlddb.gui.app.Messages;
import org.duckdns.hjow.helloworlddb.gui.app.Settings;
import org.duckdns.hjow.helloworlddb.gui.ui.MainWindow;
import org.duckdns.hjow.helloworlddb.gui.ui.Theme;
import org.duckdns.hjow.helloworlddb.gui.ui.UiScale;

/** 프로그램의 시작과 종료를 맡는다. */
public final class Main {
    private final AppPaths paths;
    private final Settings settings;
    private MainWindow window;

    private Main(AppPaths paths, Settings settings) {
        this.paths = paths;
        this.settings = settings;
    }

    public static void main(String[] arguments) {
        if (arguments.length == 1 && arguments[0].equals("--version")) {
            System.out.println("HelloWorldDB GUI " + version());
            return;
        }
        if (arguments.length > 0) {
            System.err.println("Unknown argument: " + arguments[0] + ". Available: --version");
            System.exit(1);
        }
        if (GraphicsEnvironment.isHeadless()) {
            System.err.println("HelloWorldDB GUI needs a graphical desktop.");
            System.exit(1);
        }
        AppPaths paths = AppPaths.detect();
        AppLog.open(paths.logDirectory());
        AppLog.info("Started. version: " + version() + ", java: " + System.getProperty("java.version")
                + ", os: " + System.getProperty("os.name"));
        Main program = new Main(paths, Settings.load(paths.settingsFile()));
        Thread.setDefaultUncaughtExceptionHandler(new CrashHandler(program::showError));
        // macOS의 메뉴 위치는 룩앤필을 읽기 전에 정해야 한다.
        System.setProperty("apple.laf.useScreenMenuBar", "true");
        SwingUtilities.invokeLater(program::start);
    }

    /** 배포 JAR의 매니페스트에 적힌 버전이다. */
    static String version() {
        String version = Main.class.getPackage().getImplementationVersion();
        return version == null ? "development" : version;
    }

    private void start() {
        try {
            Messages.select(settings.get(MainWindow.LANGUAGE_KEY, null), Locale.getDefault());
            UiScale.install();
            Theme.install(settings.get(Theme.KEY, null));
            window = new MainWindow(settings, this::exit,
                    () -> Messages.text("about.text", version(), System.getProperty("java.version"), paths.home()));
            window.show();
        } catch (RuntimeException | Error error) {
            // 창이 없는 채로 프로세스만 남지 않게 한다.
            AppLog.error("Cannot open the main window", error);
            showError(error);
            AppLog.close();
            System.exit(1);
        }
    }

    private void exit() {
        window.close();
        try {
            settings.save();
        } catch (IOException error) {
            AppLog.warn("Cannot save the settings", error);
        }
        AppLog.info("Exited.");
        AppLog.close();
        System.exit(0);
    }

    private void showError(Throwable error) {
        String summary = error.getClass().getSimpleName() + (error.getMessage() == null ? "" : ": " + error.getMessage());
        if (summary.length() > 500) summary = summary.substring(0, 500) + "...";
        JOptionPane.showMessageDialog(window == null ? null : window.frame(),
                Messages.text("error.text", AppLog.sanitize(summary), paths.logDirectory()),
                Messages.text("error.title"), JOptionPane.ERROR_MESSAGE);
    }
}
