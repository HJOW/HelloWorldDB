package org.duckdns.hjow.helloworlddb.gui.ui;

import java.awt.Font;
import java.awt.Toolkit;
import java.util.ArrayList;
import java.util.Locale;
import javax.swing.UIDefaults;
import javax.swing.UIManager;
import javax.swing.plaf.FontUIResource;

/**
 * 화면 배율이다. 자바 9 이상은 자바가 화면 전체를 확대하지만 자바 8은 그렇지 않으므로,
 * 자바 8에서는 화면 해상도로 배율을 구해 글꼴과 크기에 직접 곱한다.
 */
public final class UiScale {
    /** 배율을 직접 정하는 시스템 속성이다. 예: 1.5 */
    public static final String PROPERTY = "hwdb.gui.scale";

    private static double detected = 1;
    private static double factor = 1;

    private UiScale() {
    }

    /** 배율을 정한다. 룩앤필과 화면을 만들기 전에 한 번 부른다. */
    public static void install() {
        detected = detect(System.getProperty("java.specification.version", ""), System.getProperty("os.name", ""),
                Toolkit.getDefaultToolkit().getScreenResolution());
        factor = choose(System.getProperty(PROPERTY), detected);
    }

    /** 지금 룩앤필의 글꼴에 배율을 적용한다. 룩앤필을 바꾸면 기본값이 새로 생기므로 그때마다 부른다. */
    static void scaleFonts() {
        // Windows와 GTK 룩앤필의 글꼴은 이미 화면 해상도를 따르므로 나머지 배율만 곱한다.
        String look = UIManager.getLookAndFeel().getID();
        boolean followsScreen = "Windows".equals(look) || "GTK".equals(look);
        double ratio = factor / (followsScreen ? detected : 1);
        if (Math.abs(ratio - 1) < 0.01) return;
        UIDefaults defaults = UIManager.getLookAndFeelDefaults();
        for (Object key : new ArrayList<Object>(defaults.keySet())) {
            Object value = defaults.get(key);
            if (value instanceof FontUIResource) {
                Font font = (Font) value;
                defaults.put(key, new FontUIResource(font.deriveFont((float) (font.getSize2D() * ratio))));
            }
        }
    }

    /** 자바가 스스로 확대하지 않는 환경에서만 1이 아닌 값을 돌려준다. */
    static double detect(String javaVersion, String osName, int dpi) {
        boolean automatic = !"1.8".equals(javaVersion) || osName.toLowerCase(Locale.ROOT).startsWith("mac");
        return automatic ? 1 : clamp(dpi / 96.0);
    }

    static double choose(String override, double detected) {
        if (override == null) return detected;
        try {
            return clamp(Double.parseDouble(override.trim()));
        } catch (NumberFormatException error) {
            return detected;
        }
    }

    private static double clamp(double value) {
        return value >= 1 ? Math.min(value, 4) : 1; // NaN도 1이 된다.
    }

    /** 96 DPI 기준의 크기를 현재 배율로 바꾼다. */
    public static int px(int size) {
        return (int) Math.round(size * factor);
    }

    /** 현재 배율의 값을 96 DPI 기준으로 되돌린다. 배율이 다른 실행에서도 저장한 크기를 쓰기 위한 것이다. */
    public static int unscale(int size) {
        return (int) Math.round(size / factor);
    }
}
