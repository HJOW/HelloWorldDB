package org.duckdns.hjow.helloworlddb.gui;

import static org.duckdns.hjow.helloworlddb.gui.Check.same;
import static org.duckdns.hjow.helloworlddb.gui.Check.test;
import static org.duckdns.hjow.helloworlddb.gui.Check.yes;

import java.awt.Component;
import java.awt.Container;
import java.awt.EventQueue;
import java.awt.Frame;
import java.awt.Graphics2D;
import java.awt.Window;
import java.awt.event.InputMethodEvent;
import java.awt.event.WindowEvent;
import java.awt.font.TextHitInfo;
import java.awt.image.BufferedImage;
import java.io.File;
import java.text.AttributedString;
import java.util.concurrent.Callable;
import java.util.concurrent.FutureTask;
import javax.imageio.ImageIO;
import javax.swing.JButton;
import javax.swing.JComboBox;
import javax.swing.JDialog;
import javax.swing.JEditorPane;
import javax.swing.JFrame;
import javax.swing.JLabel;
import javax.swing.JMenu;
import javax.swing.JMenuItem;
import javax.swing.JScrollPane;
import javax.swing.JTabbedPane;
import javax.swing.UIManager;

/** 배포 JAR의 Main을 그대로 실행해 실제 창을 확인하고, 창을 닫아 정상 종료되는지 본다. 종료 코드는 실행기가 확인한다. */
public final class WindowTest {
    private static final String SAMPLE = "-- 주석: 고객별 합계\nSELECT C.NAME, SUM(O.PRICE * 1.1) AS \"합계\"\n  FROM CUSTOMER C\n"
            + "  LEFT JOIN ORDERS O ON O.CUSTOMER_ID = C.ID\n WHERE C.PATH <> 'C:\\' AND O.REG_DATE >= TIMESTAMP '2026-01-01 00:00:00'\n"
            + " GROUP BY C.NAME\nOFFSET 10 ROWS FETCH NEXT 5 ROWS ONLY";
    private static final String HANGUL = "한글 가나다 SELECT 'Hello World'";

    private WindowTest() {
    }

    /** @param arguments 화면을 저장할 PNG 경로, 저장할 창 너비, 시작할 때 기대하는 룩앤필, 끝낼 때 고를 룩앤필 */
    public static void main(String[] arguments) {
        try {
            run(arguments);
        } catch (Throwable error) {
            // 그대로 두면 프로그램의 예외 처리기가 대화 상자를 띄우고 기다리므로 여기서 바로 실패로 끝낸다.
            error.printStackTrace();
            Runtime.getRuntime().halt(1);
        }
    }

    private static void run(String[] arguments) throws Exception {
        Main.main(new String[0]);
        JFrame frame = await("주 화면", () -> {
            for (Frame candidate : Frame.getFrames()) {
                if ("mainWindow".equals(candidate.getName()) && candidate.isShowing()) return (JFrame) candidate;
            }
            return null;
        });
        test("배포 JAR에서 실행했다", () -> {
            String location = Main.class.getProtectionDomain().getCodeSource().getLocation().getPath();
            yes(location.endsWith(".jar"), location);
        });
        test("화면의 영역과 메뉴가 있다", () -> edt(() -> {
            for (String name : new String[] {"objectTree", "editorTabs", "sqlEditor", "resultTabs", "resultTable", "caretStatus"}) {
                yes(find(frame, name) != null, "없는 영역: " + name);
            }
            same(3, frame.getJMenuBar().getMenuCount());
            same(1, tabs(frame).getTabCount());
            return null;
        }));
        test("시작할 때의 룩앤필은 " + arguments[2] + "이다", () -> same(arguments[2], UIManager.getLookAndFeel().getName()));
        test("모든 화면 글꼴이 한글을 표시할 수 있다", () -> edt(() -> {
            checkFonts(frame.getRootPane());
            return null;
        }));
        test("입력기의 조합 중 글자와 확정 글자를 받고 한 번에 실행 취소한다", () -> edt(() -> {
            JEditorPane text = editor(frame);
            yes(text.getInputMethodRequests() != null, "입력기를 쓸 수 없다");
            compose(text, "ㅎ", 0);
            compose(text, "하", 0);
            same("하", text.getText());
            compose(text, "한", 0);
            compose(text, "한", 1);
            same("한", text.getText());
            click(frame, "menu.edit.undo");
            same("", text.getText());
            click(frame, "menu.edit.redo");
            same("한", text.getText());
            text.setText("");
            return null;
        }));
        test("커서 위치를 줄과 칸으로 보인다", () -> edt(() -> {
            JEditorPane text = editor(frame);
            text.setText("SELECT 1\n한글" + new String(Character.toChars(0x1F600)));
            text.setCaretPosition(text.getDocument().getLength());
            String status = ((JLabel) find(frame, "caretStatus")).getText();
            same("줄 2, 칸 " + EXPECTED_COLUMN, status);
            return null;
        }));
        test("탭을 열고, 내용이 있는 탭은 확인한 뒤 닫는다", () -> {
            edt(() -> { click(frame, "menu.file.newTab"); editor(frame).setText(HANGUL); return null; });
            EventQueue.invokeLater(() -> click(frame, "menu.file.closeTab"));
            answer(1); // 취소
            same(2, edt(() -> tabs(frame).getTabCount()));
            EventQueue.invokeLater(() -> click(frame, "menu.file.closeTab"));
            answer(0); // 확인
            same(1, edt(() -> tabs(frame).getTabCount()));
            edt(() -> { editor(frame).setText(""); click(frame, "menu.file.closeTab"); return null; });
            same(1, edt(() -> tabs(frame).getTabCount())); // 마지막 탭을 닫으면 빈 탭을 새로 연다.
        });
        test("처리되지 않은 예외를 화면에 알리고 계속 실행한다", () -> {
            EventQueue.invokeLater(() -> { throw new IllegalStateException("시험 예외 IDENTIFIED BY 'secret'"); });
            JDialog dialog = dialog();
            yes("예기치 못한 오류".equals(dialog.getTitle()), dialog.getTitle());
            answer(0);
        });
        test("줄번호는 스크롤해도 맞다", () -> edt(() -> {
            StringBuilder lines = new StringBuilder();
            for (int i = 1; i <= 300; i++) lines.append("SELECT ").append(i).append('\n');
            editor(frame).setText(lines.toString());
            editor(frame).setCaretPosition(0);
            JScrollPane scroll = (JScrollPane) tabs(frame).getSelectedComponent();
            frame.validate();
            Component numbers = scroll.getRowHeader().getView();
            int height = editor(frame).getFontMetrics(editor(frame).getFont()).getHeight();
            BufferedImage all = strip(numbers, 0, height * 310);
            BufferedImage part = strip(numbers, height * 200, height * 5);
            yes(equal(all.getSubimage(0, height * 200, all.getWidth(), height * 5), part), "일부만 그리면 줄번호가 달라진다");
            yes(!equal(all.getSubimage(0, height * 100, all.getWidth(), height * 5), part), "줄번호가 바뀌지 않는다");
            // 줄번호와 글의 세로 위치가 같다.
            same(editor(frame).modelToView(editor(frame).getDocument().getDefaultRootElement().getElement(200).getStartOffset()).y,
                    ((javax.swing.JComponent) numbers).getInsets().top + 200 * height);
            return null;
        }));
        test("구문을 색으로 그리고 커서 위치와 글자 위치가 맞다", () -> edt(() -> {
            JEditorPane text = editor(frame);
            text.setText("SELECT A, '가나다', 12 FROM T WHERE B = 'x' AND C = 34 OR D = 'y' -- 끝M");
            text.setCaretPosition(0);
            frame.validate();
            double scale = frame.getGraphicsConfiguration().getDefaultTransform().getScaleX();
            BufferedImage image = paint(text, scale);
            int right = 0;
            java.util.Set<Integer> colors = new java.util.HashSet<Integer>();
            for (int x = 0; x < image.getWidth(); x++) {
                for (int y = 0; y < image.getHeight(); y++) {
                    int color = image.getRGB(x, y) & 0xffffff;
                    if (color != 0xffffff) right = x;
                    colors.add(color);
                }
            }
            yes(colors.size() > 4, "색이 부족하다: " + colors.size());
            double end = text.modelToView(text.getDocument().getLength()).x * scale;
            yes(Math.abs(end - right) <= 3 * Math.max(scale, text.getFont().getSize() / 14.0), "커서 " + end + ", 글자 끝 " + right);
            // 일부를 선택하면 줄을 나누어 그린다. 글자의 위치는 그대로여야 한다.
            text.select(3, 30);
            BufferedImage selected = paint(text, scale);
            int selectedRight = 0;
            for (int x = 0; x < selected.getWidth(); x++) for (int y = 0; y < selected.getHeight(); y++) if ((selected.getRGB(x, y) & 0xffffff) != 0xffffff) selectedRight = x;
            yes(Math.abs(selectedRight - right) <= 2 * scale, "선택하면 글자가 움직인다: " + right + ", " + selectedRight);
            return null;
        }));
        test("모든 룩앤필로 바꾸고 편집기를 그대로 쓴다", () -> {
            edt(() -> { editor(frame).setText(SAMPLE); return null; });
            for (UIManager.LookAndFeelInfo info : UIManager.getInstalledLookAndFeels()) {
                changeLook(frame, info.getName(), "button.ok");
                same(info.getClassName(), UIManager.getLookAndFeel().getClass().getName());
                edt(() -> {
                    JEditorPane text = editor(frame);
                    same(SAMPLE, text.getDocument().getText(0, text.getDocument().getLength()));
                    same(java.awt.Color.WHITE, text.getBackground());
                    yes(text.getInputMap().get(javax.swing.KeyStroke.getKeyStroke("control H")) != null, "단축키가 사라졌다");
                    yes(((JScrollPane) tabs(frame).getSelectedComponent()).getRowHeader() != null, "줄번호가 사라졌다");
                    text.setCaretPosition(0);
                    text.replaceSelection("X");
                    // SyntaxPane은 같은 줄에서 이어진 편집을 한 번에 취소한다.
                    click(frame, "menu.edit.undo");
                    yes(!text.getText().startsWith("X"), "실행 취소가 되지 않는다");
                    click(frame, "menu.edit.redo");
                    same("X" + SAMPLE, text.getDocument().getText(0, text.getDocument().getLength()));
                    text.setText(SAMPLE);
                    checkFonts(frame.getRootPane());
                    paint(frame.getRootPane(), 1);
                    return null;
                });
            }
        });
        test("설정 창에서 취소하면 바뀌지 않는다", () -> {
            changeLook(frame, "Nimbus", "button.apply");
            JDialog dialog = dialog();
            capture(dialog.getRootPane(), new File(arguments[0].replace(".png", "-settings.png")));
            edt(() -> { choose(dialog, "Metal"); ((JButton) find(dialog, "button.cancel")).doClick(0); return null; });
            await("설정 창 닫힘", () -> dialog.isShowing() ? null : dialog);
            same("Nimbus", UIManager.getLookAndFeel().getName());
        });
        edt(() -> { editor(frame).setText(SAMPLE); return null; });
        capture(frame.getRootPane(), new File(arguments[0]));
        changeLook(frame, arguments[3], "button.ok");
        int width = Integer.parseInt(arguments[1]);
        edt(() -> { frame.setBounds(120, 90, width, 700); return null; });
        await("창 크기", () -> frame.getWidth() == width ? frame : null);
        // 두 번째 실행은 최대화한 채 저장한 상태에서 시작한다. 창을 줄여도 결과 영역이 남아야 한다.
        test("창을 줄여도 결과 영역이 비율대로 남는다", () -> await("결과 영역 높이", () -> {
            double results = find(frame, "resultTabs").getHeight();
            double share = results / (results + find(frame, "editorTabs").getHeight());
            return share > 0.35 && share < 0.45 ? frame : null;
        }));
        edt(() -> { frame.setExtendedState(JFrame.MAXIMIZED_BOTH); return null; });
        await("최대화", () -> frame.getWidth() > width ? frame : null);

        // 여기서 결과를 낸다. 창을 닫으면 Main이 프로세스를 끝내며, 끝내지 않으면 실행기의 제한 시간에 걸린다.
        Check.finish();
        EventQueue.invokeLater(() -> frame.dispatchEvent(new WindowEvent(frame, WindowEvent.WINDOW_CLOSING)));
        answer(0); // 편집기에 내용이 있으므로 한 번 확인한다.
    }

    private static final int EXPECTED_COLUMN = 5;

    /** 설정 창을 열어 룩앤필을 고르고 단추를 누른다. */
    private static void changeLook(JFrame frame, String name, String button) throws Exception {
        EventQueue.invokeLater(() -> click(frame, "menu.file.settings"));
        JDialog dialog = dialog();
        same("settingsDialog", dialog.getName());
        edt(() -> { choose(dialog, name); ((JButton) find(dialog, button)).doClick(0); return null; });
        if (button.equals("button.ok")) await("설정 창 닫힘", () -> dialog.isShowing() ? null : dialog);
    }

    private static void choose(JDialog dialog, String look) {
        JComboBox<?> box = (JComboBox<?>) find(dialog, "lookAndFeel");
        for (int i = 0; i < box.getItemCount(); i++) {
            if (box.getItemAt(i).toString().equals(look)) {
                box.setSelectedIndex(i);
                return;
            }
        }
        throw new AssertionError("없는 룩앤필: " + look);
    }

    private static BufferedImage strip(Component component, int y, int height) {
        BufferedImage image = new BufferedImage(component.getWidth(), height, BufferedImage.TYPE_INT_RGB);
        Graphics2D graphics = image.createGraphics();
        graphics.translate(0, -y);
        graphics.setClip(0, y, component.getWidth(), height);
        component.print(graphics);
        graphics.dispose();
        return image;
    }

    private static boolean equal(BufferedImage a, BufferedImage b) {
        for (int x = 0; x < a.getWidth(); x++) for (int y = 0; y < a.getHeight(); y++) if (a.getRGB(x, y) != b.getRGB(x, y)) return false;
        return true;
    }

    private static BufferedImage paint(Component root, double scale) {
        BufferedImage target = new BufferedImage((int) (root.getWidth() * scale), (int) (root.getHeight() * scale), BufferedImage.TYPE_INT_RGB);
        Graphics2D graphics = target.createGraphics();
        graphics.scale(scale, scale);
        root.printAll(graphics);
        graphics.dispose();
        return target;
    }

    private static void compose(JEditorPane text, String value, int committed) {
        text.dispatchEvent(new InputMethodEvent(text, InputMethodEvent.INPUT_METHOD_TEXT_CHANGED,
                new AttributedString(value).getIterator(), committed, TextHitInfo.leading(0), null));
    }

    private static void checkFonts(Component component) {
        if (component.getFont() != null) {
            yes(component.getFont().canDisplayUpTo(HANGUL) == -1, component.getClass() + " " + component.getFont());
        }
        if (component instanceof Container) for (Component child : ((Container) component).getComponents()) checkFonts(child);
    }

    private static JTabbedPane tabs(JFrame frame) {
        return (JTabbedPane) find(frame, "editorTabs");
    }

    private static JEditorPane editor(JFrame frame) {
        return (JEditorPane) find((Container) tabs(frame).getSelectedComponent(), "sqlEditor");
    }

    private static Component find(Container root, String name) {
        for (Component child : root.getComponents()) {
            if (name.equals(child.getName())) return child;
            Component found = child instanceof Container ? find((Container) child, name) : null;
            if (found != null) return found;
        }
        return null;
    }

    private static void click(JFrame frame, String name) {
        for (int i = 0; i < frame.getJMenuBar().getMenuCount(); i++) {
            JMenu menu = frame.getJMenuBar().getMenu(i);
            for (Component item : menu.getMenuComponents()) {
                if (name.equals(item.getName())) {
                    ((JMenuItem) item).doClick(0);
                    return;
                }
            }
        }
        throw new AssertionError("없는 메뉴: " + name);
    }

    private static JDialog dialog() throws Exception {
        return await("대화 상자", () -> {
            for (Window window : Window.getWindows()) if (window instanceof JDialog && window.isShowing()) return (JDialog) window;
            return null;
        });
    }

    /** 떠 있는 대화 상자의 단추를 왼쪽부터 센 번호로 누르고 닫힐 때까지 기다린다. */
    private static void answer(int index) throws Exception {
        JDialog dialog = dialog();
        edt(() -> { buttons(dialog.getContentPane(), new int[] {index}).doClick(0); return null; });
        await("대화 상자 닫힘", () -> dialog.isShowing() ? null : dialog);
    }

    private static JButton buttons(Container root, int[] remaining) {
        for (Component child : root.getComponents()) {
            if (child instanceof JButton && remaining[0]-- == 0) return (JButton) child;
            JButton found = child instanceof Container ? buttons((Container) child, remaining) : null;
            if (found != null) return found;
        }
        return null;
    }

    private static void capture(Component root, File file) throws Exception {
        BufferedImage image = edt(() -> paint(root, root.getGraphicsConfiguration().getDefaultTransform().getScaleX()));
        yes(ImageIO.write(image, "png", file), "화면을 저장할 수 없다");
    }

    private static <T> T edt(Callable<T> body) throws Exception {
        FutureTask<T> task = new FutureTask<T>(body);
        EventQueue.invokeLater(task);
        return task.get();
    }

    private static <T> T await(String what, Callable<T> condition) throws Exception {
        long deadline = System.nanoTime() + 5000000000L;
        while (System.nanoTime() < deadline) {
            T value = edt(condition);
            if (value != null) return value;
            Thread.sleep(20);
        }
        throw new AssertionError("기다리던 상태가 되지 않았다: " + what);
    }
}
