package org.duckdns.hjow.helloworlddb.gui.ui;

import de.sciss.syntaxpane.SyntaxView;
import de.sciss.syntaxpane.actions.ActionUtils;
import de.sciss.syntaxpane.components.LineNumbersRuler;
import de.sciss.syntaxpane.util.Configuration;
import java.awt.Color;
import java.awt.FontMetrics;
import java.awt.Graphics;
import java.awt.Graphics2D;
import java.awt.Insets;
import java.awt.Rectangle;
import javax.swing.JEditorPane;

/**
 * SyntaxPane의 줄번호이다. SyntaxPane 1.2.3은 줄 바꿈을 끈 상태에서 스크롤하면 보이는 첫 줄을 언제나 1로 그리므로
 * 그리기만 바꾼다. SyntaxPane이 이름으로 찾아 만들기 때문에 공개 클래스여야 한다.
 */
public final class LineNumbers extends LineNumbersRuler {
    private static final long serialVersionUID = 1L;

    private transient JEditorPane editor;
    private Color currentLine;

    @Override
    public void config(Configuration config) {
        super.config(config);
        currentLine = config.getColor(PROPERTY_CURRENT_BACK, getBackground());
    }

    @Override
    public void install(JEditorPane pane) {
        editor = pane;
        super.install(pane);
    }

    @Override
    public void paintComponent(Graphics graphics) {
        Rectangle clip = graphics.getClipBounds();
        graphics.setColor(getBackground());
        graphics.fillRect(clip.x, clip.y, clip.width, clip.height);
        SyntaxView.setRenderingHits((Graphics2D) graphics);
        graphics.setFont(getFont());

        FontMetrics metrics = getFontMetrics(getFont());
        Insets insets = getInsets();
        int height = metrics.getHeight();
        int count = ActionUtils.getLineCount(editor);
        int caret = editor.getDocument().getDefaultRootElement().getElementIndex(editor.getCaretPosition());
        int first = Math.max(0, (clip.y - insets.top) / height);
        int last = Math.min(count - 1, (clip.y + clip.height - insets.top) / height);
        for (int line = first; line <= last; line++) {
            int y = insets.top + line * height;
            if (line == caret) {
                graphics.setColor(currentLine);
                graphics.fillRect(0, y, getWidth(), height);
            }
            graphics.setColor(getForeground());
            String number = Integer.toString(line + 1);
            graphics.drawString(number, getWidth() - insets.right - metrics.stringWidth(number), y + metrics.getAscent());
        }
    }
}
