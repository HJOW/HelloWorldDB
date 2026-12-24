package org.duckdns.hjow.helloworlddb.gui.ui;

import java.awt.Window;
import javax.swing.SwingUtilities;
import javax.swing.UIManager;
import javax.swing.UIManager.LookAndFeelInfo;
import org.duckdns.hjow.helloworlddb.gui.app.AppLog;

/** 룩앤필을 고르고 적용한다. 자바에 설치된 것만 쓰며 기본은 Nimbus이다. */
public final class Theme {
    /** 룩앤필의 클래스 이름을 적는 설정 키이다. 값이 없으면 기본값을 쓴다. */
    public static final String KEY = "lookAndFeel";
    private static final String DEFAULT_NAME = "Nimbus";

    private Theme() {
    }

    /** 화면을 만들기 전에 부른다. 저장한 룩앤필을 쓸 수 없으면 기본 룩앤필로 시작한다. */
    public static void install(String saved) {
        LookAndFeelInfo chosen = choose(saved, UIManager.getInstalledLookAndFeels());
        LookAndFeelInfo fallback = choose(null, UIManager.getInstalledLookAndFeels());
        if (!set(chosen.getClassName()) && !set(fallback.getClassName())) UiScale.scaleFonts();
    }

    /**
     * 떠 있는 창에도 바로 적용한다.
     * @return 적용하지 못해 쓰던 룩앤필을 그대로 두었으면 false
     */
    static boolean change(String className) {
        if (!set(className)) return false;
        for (Window window : Window.getWindows()) SwingUtilities.updateComponentTreeUI(window);
        return true;
    }

    static String current() {
        return UIManager.getLookAndFeel().getClass().getName();
    }

    /** 설정 파일에 적힌 임의의 클래스를 읽지 않도록 설치된 목록에 있는 것만 고른다. */
    static LookAndFeelInfo choose(String saved, LookAndFeelInfo[] installed) {
        for (LookAndFeelInfo info : installed) if (info.getClassName().equals(saved)) return info;
        for (LookAndFeelInfo info : installed) if (info.getName().equals(DEFAULT_NAME)) return info;
        return installed[0];
    }

    private static boolean set(String className) {
        try {
            UIManager.setLookAndFeel(className);
        } catch (Exception error) {
            AppLog.warn("Cannot use the look and feel: " + className, error);
            return false;
        }
        UiScale.scaleFonts();
        return true;
    }
}
