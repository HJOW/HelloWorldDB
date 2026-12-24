package org.duckdns.hjow.helloworlddb.gui.ui;

import java.awt.BorderLayout;
import java.awt.FlowLayout;
import java.awt.GridBagConstraints;
import java.awt.GridBagLayout;
import java.awt.Insets;
import java.awt.event.ActionListener;
import java.awt.event.KeyEvent;
import java.io.IOException;
import java.util.Objects;
import javax.swing.BorderFactory;
import javax.swing.JButton;
import javax.swing.JComboBox;
import javax.swing.JComponent;
import javax.swing.JDialog;
import javax.swing.JFrame;
import javax.swing.JLabel;
import javax.swing.JOptionPane;
import javax.swing.JPanel;
import javax.swing.KeyStroke;
import javax.swing.UIManager;
import javax.swing.UIManager.LookAndFeelInfo;
import org.duckdns.hjow.helloworlddb.gui.app.AppLog;
import org.duckdns.hjow.helloworlddb.gui.app.Messages;
import org.duckdns.hjow.helloworlddb.gui.app.Settings;

/** 설정 창이다. 룩앤필은 바로 바뀌고 언어는 다음 실행부터 바뀐다. */
final class SettingsDialog {
    /** 고를 수 있는 값과 화면에 보일 이름이다. */
    private static final class Choice {
        final String value;
        final String label;

        Choice(String value, String label) {
            this.value = value;
            this.label = label;
        }

        @Override
        public String toString() {
            return label;
        }
    }

    private final Settings settings;
    private final Runnable lookChanged;
    private final JDialog dialog;
    private final JComboBox<Choice> look = new JComboBox<Choice>();
    private final JComboBox<Choice> language = new JComboBox<Choice>();

    /** @param lookChanged 룩앤필을 바꾼 뒤 주 화면이 할 일 */
    SettingsDialog(JFrame owner, Settings settings, Runnable lookChanged) {
        this.settings = settings;
        this.lookChanged = lookChanged;
        dialog = new JDialog(owner, Messages.text("settings.title"), true);
        dialog.setName("settingsDialog");
        dialog.setDefaultCloseOperation(JDialog.DISPOSE_ON_CLOSE);

        look.setName("lookAndFeel");
        for (LookAndFeelInfo info : UIManager.getInstalledLookAndFeels()) look.addItem(new Choice(info.getClassName(), info.getName()));
        select(look, Theme.current());
        language.setName("language");
        language.addItem(new Choice(null, Messages.text("settings.language.system")));
        language.addItem(new Choice("en", "English")); // 언어 이름은 그 언어로 적는다.
        language.addItem(new Choice("ko", "한국어"));
        select(language, settings.get(MainWindow.LANGUAGE_KEY, null));

        JPanel form = new JPanel(new GridBagLayout());
        form.setBorder(BorderFactory.createEmptyBorder(UiScale.px(12), UiScale.px(12), UiScale.px(4), UiScale.px(12)));
        row(form, 0, "settings.look", look);
        row(form, 1, "settings.language", language);
        form.add(new JLabel(Messages.text("settings.language.restart")), cell(1, 2));

        JPanel buttons = new JPanel(new FlowLayout(FlowLayout.RIGHT, UiScale.px(6), UiScale.px(8)));
        JButton ok = button(buttons, "button.ok", event -> { if (apply()) dialog.dispose(); });
        button(buttons, "button.cancel", event -> dialog.dispose());
        button(buttons, "button.apply", event -> apply());
        dialog.add(form, BorderLayout.CENTER);
        dialog.add(buttons, BorderLayout.SOUTH);
        dialog.getRootPane().setDefaultButton(ok);
        dialog.getRootPane().registerKeyboardAction(event -> dialog.dispose(), KeyStroke.getKeyStroke(KeyEvent.VK_ESCAPE, 0),
                JComponent.WHEN_IN_FOCUSED_WINDOW);
        dialog.pack();
        dialog.setLocationRelativeTo(owner);
    }

    void show() {
        dialog.setVisible(true);
    }

    private boolean apply() {
        String chosen = value(look);
        if (!chosen.equals(Theme.current())) {
            if (!Theme.change(chosen)) {
                select(look, Theme.current());
                JOptionPane.showMessageDialog(dialog, Messages.text("settings.look.failed"), dialog.getTitle(), JOptionPane.ERROR_MESSAGE);
                return false;
            }
            lookChanged.run();
            dialog.pack(); // 룩앤필마다 글꼴과 여백이 다르다.
        }
        settings.set(Theme.KEY, chosen);
        settings.set(MainWindow.LANGUAGE_KEY, value(language));
        try {
            settings.save();
        } catch (IOException error) {
            AppLog.warn("Cannot save the settings", error); // 끝낼 때 다시 저장한다.
        }
        return true;
    }

    private static String value(JComboBox<Choice> box) {
        return box.getItemAt(box.getSelectedIndex()).value;
    }

    private static void select(JComboBox<Choice> box, String value) {
        for (int i = 0; i < box.getItemCount(); i++) if (Objects.equals(box.getItemAt(i).value, value)) box.setSelectedIndex(i);
    }

    private static void row(JPanel form, int y, String key, JComponent field) {
        JLabel label = new JLabel(Messages.text(key));
        label.setLabelFor(field);
        form.add(label, cell(0, y));
        form.add(field, cell(1, y));
    }

    private static GridBagConstraints cell(int x, int y) {
        return new GridBagConstraints(x, y, 1, 1, x, 0, GridBagConstraints.LINE_START, GridBagConstraints.HORIZONTAL,
                new Insets(UiScale.px(3), UiScale.px(3), UiScale.px(3), UiScale.px(3)), 0, 0);
    }

    private static JButton button(JPanel panel, String key, ActionListener listener) {
        JButton button = new JButton(Messages.text(key));
        button.setName(key);
        button.addActionListener(listener);
        panel.add(button);
        return button;
    }
}
