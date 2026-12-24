package org.duckdns.hjow.helloworlddb.gui.ui;

import java.awt.BorderLayout;
import java.awt.Dimension;
import java.awt.GraphicsConfiguration;
import java.awt.GraphicsDevice;
import java.awt.GraphicsEnvironment;
import java.awt.Insets;
import java.awt.Rectangle;
import java.awt.Toolkit;
import java.awt.event.ActionListener;
import java.awt.event.ComponentAdapter;
import java.awt.event.ComponentEvent;
import java.awt.event.InputEvent;
import java.awt.event.KeyEvent;
import java.awt.event.WindowAdapter;
import java.awt.event.WindowEvent;
import java.util.ArrayList;
import java.util.List;
import java.util.function.Supplier;
import javax.swing.Action;
import javax.swing.BorderFactory;
import javax.swing.JComponent;
import javax.swing.JFrame;
import javax.swing.JLabel;
import javax.swing.JMenu;
import javax.swing.JMenuBar;
import javax.swing.JMenuItem;
import javax.swing.JOptionPane;
import javax.swing.JPanel;
import javax.swing.JPopupMenu;
import javax.swing.JScrollPane;
import javax.swing.JSplitPane;
import javax.swing.JTabbedPane;
import javax.swing.JTable;
import javax.swing.JTextArea;
import javax.swing.JTree;
import javax.swing.KeyStroke;
import javax.swing.WindowConstants;
import javax.swing.table.DefaultTableModel;
import javax.swing.text.DefaultEditorKit;
import javax.swing.text.TextAction;
import javax.swing.tree.DefaultMutableTreeNode;
import org.duckdns.hjow.helloworlddb.gui.app.Messages;
import org.duckdns.hjow.helloworlddb.gui.app.Settings;

/** 주 화면의 뼈대이다. 왼쪽은 객체 탐색, 오른쪽 위는 SQL 탭, 아래는 결과이다. 모든 메서드는 EDT에서 부른다. */
public final class MainWindow {
    /** 언어 설정 키이다. 값이 없으면 시스템 언어를 따른다. */
    public static final String LANGUAGE_KEY = "language";
    private static final int SHORTCUT = Toolkit.getDefaultToolkit().getMenuShortcutKeyMask();

    private final Settings settings;
    private final Runnable exit;
    private final Supplier<String> about;
    private final JFrame frame = new JFrame(Messages.text("app.title"));
    private final JTabbedPane editorTabs = new JTabbedPane(JTabbedPane.TOP, JTabbedPane.SCROLL_TAB_LAYOUT);
    private final List<SqlEditor> editors = new ArrayList<SqlEditor>();
    private final JTable resultTable = new JTable(new DefaultTableModel());
    private final JLabel caretStatus = new JLabel(" ");
    private final JSplitPane mainSplit;
    private final JSplitPane workSplit;
    private Rectangle normalBounds;
    private int nextTab = 1;

    /**
     * @param exit 화면을 닫아도 된다고 확인한 뒤 프로그램을 끝내는 동작
     * @param about 정보 대화 상자에 보일 문구
     */
    public MainWindow(Settings settings, Runnable exit, Supplier<String> about) {
        this.settings = settings;
        this.exit = exit;
        this.about = about;

        editorTabs.setName("editorTabs");
        editorTabs.addChangeListener(event -> updateCaretStatus());
        // 편집기와 결과는 비율로 나눈다. 최대화한 창에서 저장한 위치가 작은 창의 결과를 가리지 않게 하기 위한 것이다.
        workSplit = split(JSplitPane.VERTICAL_SPLIT, editorTabs, resultTabs());
        workSplit.setResizeWeight(Math.max(100, Math.min(900, settings.getInt("divider.results", 600))) / 1000.0);
        mainSplit = split(JSplitPane.HORIZONTAL_SPLIT, objectTree(), workSplit);

        frame.setName("mainWindow");
        frame.setJMenuBar(menuBar());
        frame.add(mainSplit, BorderLayout.CENTER);
        frame.add(statusBar(), BorderLayout.SOUTH);
        frame.setMinimumSize(new Dimension(UiScale.px(480), UiScale.px(320)));
        frame.setDefaultCloseOperation(WindowConstants.DO_NOTHING_ON_CLOSE);
        frame.addWindowListener(new WindowAdapter() {
            @Override
            public void windowClosing(WindowEvent event) {
                requestExit();
            }
        });
        newTab();
        restoreBounds();
    }

    public void show() {
        frame.setVisible(true);
        // 비율과 상한은 크기가 정해진 뒤에만 적용할 수 있다.
        int objects = UiScale.px(Math.max(0, settings.getInt("divider.objects", 240)));
        mainSplit.setDividerLocation(Math.min(objects, mainSplit.getWidth() * 2 / 3));
        workSplit.setDividerLocation(workSplit.getResizeWeight());
        currentEditor().text().requestFocusInWindow();
    }

    public JFrame frame() {
        return frame;
    }

    /** 창의 위치와 크기를 설정에 적고 닫는다. */
    public void close() {
        settings.set("window.x", normalBounds.x);
        settings.set("window.y", normalBounds.y);
        settings.set("window.width", UiScale.unscale(normalBounds.width));
        settings.set("window.height", UiScale.unscale(normalBounds.height));
        settings.set("window.maximized", isMaximized());
        settings.set("divider.objects", UiScale.unscale(mainSplit.getDividerLocation()));
        int height = Math.max(1, workSplit.getHeight() - workSplit.getDividerSize());
        settings.set("divider.results", Math.round(workSplit.getDividerLocation() * 1000f / height));
        frame.dispose();
    }

    private static JSplitPane split(int orientation, JComponent first, JComponent second) {
        JSplitPane pane = new JSplitPane(orientation, true, first, second);
        pane.setBorder(null);
        return pane;
    }

    private static JComponent objectTree() {
        JTree tree = new JTree(new DefaultMutableTreeNode(Messages.text("tree.empty")));
        tree.setName("objectTree");
        tree.setRowHeight(0); // 글꼴 크기에 맞춘다.
        return new JScrollPane(tree);
    }

    private JComponent resultTabs() {
        resultTable.setName("resultTable");
        fitRows(resultTable);
        JTextArea messages = new JTextArea();
        messages.setName("messageArea");
        messages.setEditable(false);
        JTabbedPane tabs = new JTabbedPane();
        tabs.setName("resultTabs");
        tabs.addTab(Messages.text("tab.results"), new JScrollPane(resultTable));
        tabs.addTab(Messages.text("tab.messages"), new JScrollPane(messages));
        return tabs;
    }

    private JComponent statusBar() {
        JPanel bar = new JPanel(new BorderLayout());
        bar.setBorder(BorderFactory.createEmptyBorder(UiScale.px(3), UiScale.px(8), UiScale.px(3), UiScale.px(8)));
        bar.add(new JLabel(Messages.text("status.disconnected")), BorderLayout.WEST);
        caretStatus.setName("caretStatus");
        bar.add(caretStatus, BorderLayout.EAST);
        return bar;
    }

    private JMenuBar menuBar() {
        JMenuBar bar = new JMenuBar();
        JMenu file = menu(bar, "menu.file");
        item(file, "menu.file.newTab", key(KeyEvent.VK_T), event -> newTab());
        item(file, "menu.file.closeTab", key(KeyEvent.VK_W), event -> closeTab());
        file.addSeparator();
        item(file, "menu.file.settings", null, event -> new SettingsDialog(frame, settings, this::updateLook).show());
        file.addSeparator();
        item(file, "menu.file.exit", key(KeyEvent.VK_Q), event -> requestExit());

        JMenu edit = menu(bar, "menu.edit");
        item(edit, "menu.edit.undo", key(KeyEvent.VK_Z), event -> withEditor(SqlEditor::undo));
        item(edit, "menu.edit.redo", KeyStroke.getKeyStroke(KeyEvent.VK_Z, SHORTCUT | InputEvent.SHIFT_MASK),
                event -> withEditor(SqlEditor::redo));
        edit.addSeparator();
        textItem(edit, "menu.edit.cut", KeyEvent.VK_X, new DefaultEditorKit.CutAction());
        textItem(edit, "menu.edit.copy", KeyEvent.VK_C, new DefaultEditorKit.CopyAction());
        textItem(edit, "menu.edit.paste", KeyEvent.VK_V, new DefaultEditorKit.PasteAction());
        item(edit, "menu.edit.selectAll", key(KeyEvent.VK_A), event -> withEditor(editor -> editor.text().selectAll()));

        item(menu(bar, "menu.help"), "menu.help.about", null, event -> JOptionPane.showMessageDialog(frame, about.get(),
                Messages.text("menu.help.about"), JOptionPane.INFORMATION_MESSAGE));
        return bar;
    }

    private static JMenu menu(JMenuBar bar, String key) {
        JMenu menu = new JMenu(Messages.text(key));
        bar.add(menu);
        return menu;
    }

    private static KeyStroke key(int code) {
        return KeyStroke.getKeyStroke(code, SHORTCUT);
    }

    private static void item(JMenu menu, String key, KeyStroke shortcut, ActionListener listener) {
        JMenuItem item = new JMenuItem(Messages.text(key));
        item.setName(key);
        item.setAccelerator(shortcut);
        item.addActionListener(listener);
        menu.add(item);
    }

    /** 편집기뿐 아니라 메시지 영역처럼 초점을 가진 글 영역 모두에 동작한다. */
    private static void textItem(JMenu menu, String key, int code, TextAction action) {
        action.putValue(Action.NAME, Messages.text(key));
        action.putValue(Action.ACCELERATOR_KEY, key(code));
        JMenuItem item = new JMenuItem(action);
        item.setName(key);
        menu.add(item);
    }

    private JPopupMenu editorPopup() {
        JPopupMenu popup = new JPopupMenu();
        popupItem(popup, "menu.edit.undo", event -> withEditor(SqlEditor::undo));
        popupItem(popup, "menu.edit.redo", event -> withEditor(SqlEditor::redo));
        popup.addSeparator();
        popupItem(popup, "menu.edit.cut", new DefaultEditorKit.CutAction());
        popupItem(popup, "menu.edit.copy", new DefaultEditorKit.CopyAction());
        popupItem(popup, "menu.edit.paste", new DefaultEditorKit.PasteAction());
        popupItem(popup, "menu.edit.selectAll", event -> withEditor(editor -> editor.text().selectAll()));
        return popup;
    }

    private static void popupItem(JPopupMenu popup, String key, ActionListener listener) {
        JMenuItem item = new JMenuItem(Messages.text(key));
        item.addActionListener(listener);
        popup.add(item);
    }

    /** 룩앤필에 따라 글꼴 크기가 다르므로 크기를 직접 정한 부분을 다시 맞춘다. */
    private void updateLook() {
        fitRows(resultTable);
        for (SqlEditor editor : editors) editor.updateLook();
    }

    private static void fitRows(JTable table) {
        table.setRowHeight(table.getFontMetrics(table.getFont()).getHeight() + UiScale.px(4));
    }

    private void newTab() {
        SqlEditor editor = new SqlEditor(this::updateCaretStatus, editorPopup());
        editors.add(editor);
        editorTabs.addTab(Messages.text("tab.editor", nextTab++), editor.view());
        editorTabs.setSelectedIndex(editors.size() - 1);
        editor.text().requestFocusInWindow();
    }

    private void closeTab() {
        SqlEditor editor = currentEditor();
        if (editor == null || !editor.isEmpty() && !confirm("editor.discardOne")) return;
        // 탭을 지우면 선택 변경 이벤트가 바로 오므로 목록을 먼저 맞춘다.
        editors.remove(editor);
        editorTabs.remove(editor.view());
        if (editors.isEmpty()) newTab();
    }

    private SqlEditor currentEditor() {
        for (SqlEditor editor : editors) if (editor.view() == editorTabs.getSelectedComponent()) return editor;
        return null;
    }

    private void withEditor(java.util.function.Consumer<SqlEditor> action) {
        SqlEditor editor = currentEditor();
        if (editor != null) action.accept(editor);
    }

    private void updateCaretStatus() {
        SqlEditor editor = currentEditor();
        caretStatus.setText(editor == null ? " " : Messages.text("status.caret", editor.line(), editor.column()));
    }

    private boolean confirm(String key) {
        return JOptionPane.showConfirmDialog(frame, Messages.text(key), Messages.text("app.title"),
                JOptionPane.OK_CANCEL_OPTION, JOptionPane.WARNING_MESSAGE) == JOptionPane.OK_OPTION;
    }

    private void requestExit() {
        for (SqlEditor editor : editors) {
            if (!editor.isEmpty()) {
                if (!confirm("editor.discardAll")) return;
                break;
            }
        }
        exit.run();
    }

    private boolean isMaximized() {
        return (frame.getExtendedState() & JFrame.MAXIMIZED_BOTH) == JFrame.MAXIMIZED_BOTH;
    }

    private void restoreBounds() {
        Rectangle saved = new Rectangle(settings.getInt("window.x", 0), settings.getInt("window.y", 0),
                UiScale.px(settings.getInt("window.width", 1100)), UiScale.px(settings.getInt("window.height", 720)));
        Rectangle primary = GraphicsEnvironment.getLocalGraphicsEnvironment().getMaximumWindowBounds();
        normalBounds = place(settings.get("window.x", null) == null ? null : saved, saved.getSize(),
                frame.getMinimumSize(), screens(), primary);
        frame.setBounds(normalBounds);
        if (settings.getBoolean("window.maximized", false)) frame.setExtendedState(JFrame.MAXIMIZED_BOTH);
        frame.addComponentListener(new ComponentAdapter() {
            @Override
            public void componentResized(ComponentEvent event) {
                remember();
            }

            @Override
            public void componentMoved(ComponentEvent event) {
                remember();
            }
        });
    }

    /** 최대화하거나 최소화한 동안의 크기는 기억하지 않는다. */
    private void remember() {
        if (frame.getExtendedState() == JFrame.NORMAL) normalBounds = frame.getBounds();
    }

    private static List<Rectangle> screens() {
        List<Rectangle> result = new ArrayList<Rectangle>();
        for (GraphicsDevice device : GraphicsEnvironment.getLocalGraphicsEnvironment().getScreenDevices()) {
            GraphicsConfiguration configuration = device.getDefaultConfiguration();
            Rectangle bounds = configuration.getBounds();
            Insets insets = Toolkit.getDefaultToolkit().getScreenInsets(configuration);
            result.add(new Rectangle(bounds.x + insets.left, bounds.y + insets.top,
                    bounds.width - insets.left - insets.right, bounds.height - insets.top - insets.bottom));
        }
        return result;
    }

    /**
     * 저장한 위치의 제목 줄을 잡을 수 있으면 그대로 쓰고, 아니면(모니터를 뗀 경우 등) 주 화면 가운데에 둔다.
     */
    static Rectangle place(Rectangle saved, Dimension size, Dimension minimum, List<Rectangle> screens, Rectangle primary) {
        int width = Math.max(size.width, minimum.width);
        int height = Math.max(size.height, minimum.height);
        if (saved != null) {
            Rectangle title = new Rectangle(saved.x, saved.y, width, 30);
            for (Rectangle screen : screens) {
                Rectangle visible = screen.intersection(title);
                if (visible.width >= 100 && visible.height >= 15) return new Rectangle(saved.x, saved.y, width, height);
            }
        }
        width = Math.min(width, primary.width);
        height = Math.min(height, primary.height);
        return new Rectangle(primary.x + (primary.width - width) / 2, primary.y + (primary.height - height) / 2, width, height);
    }
}
