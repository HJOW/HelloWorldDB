package org.duckdns.hjow.helloworlddb.gui.ui;

import de.sciss.syntaxpane.SyntaxDocument;
import de.sciss.syntaxpane.SyntaxView;
import de.sciss.syntaxpane.Token;
import de.sciss.syntaxpane.util.Configuration;
import java.awt.Graphics;
import java.util.Iterator;
import javax.swing.text.BadLocationException;
import javax.swing.text.Element;
import javax.swing.text.Segment;
import javax.swing.text.Utilities;

/**
 * SyntaxPane의 글 그리기이다. SyntaxPane 1.2.3은 토큰을 그릴 때마다 다음 위치를 정수로 맞추므로, 글자 너비가 정수가 아닌
 * 자바 9 이상의 고배율 화면에서는 오차가 쌓여 커서와 글자가 어긋난다. 토큰마다 앞의 글 전체를 다시 재어 위치를 정한다.
 */
final class SqlView extends SyntaxView {
    /** 아주 긴 줄에서 앞의 글을 되풀이해 재는 시간을 막으려고, 이 길이마다 기준점을 옮긴다. */
    private static final int ANCHOR_LENGTH = 256;

    private final Segment measured = new Segment();

    SqlView(Element element, Configuration config) {
        super(element, config);
    }

    @Override
    protected int drawUnselectedText(Graphics graphics, int x, int y, int from, int to) {
        int anchor = from;
        int anchorX = x;
        int start = from;
        Iterator<Token> tokens = ((SyntaxDocument) getDocument()).getTokens(from, to);
        while (start < to) {
            // 토큰과 토큰 사이의 빈 곳을 번갈아 한 조각씩 그린다.
            Token token = tokens.hasNext() ? tokens.next() : null;
            int[] ends = token == null ? new int[] {to} : new int[] {Math.min(token.start, to), Math.min(token.end(), to)};
            for (int end : ends) {
                if (end <= start) continue;
                int startX = anchorX + width(anchor, start, anchorX);
                super.drawUnselectedText(graphics, startX, y, start, end);
                if (start - anchor > ANCHOR_LENGTH) {
                    anchor = start;
                    anchorX = startX;
                }
                start = end;
            }
        }
        return anchorX + width(anchor, to, anchorX);
    }

    private int width(int from, int to, int x) {
        try {
            getDocument().getText(from, to - from, measured);
        } catch (BadLocationException error) {
            throw new IllegalStateException(error);
        }
        return Utilities.getTabbedTextWidth(measured, metrics, x, this, from);
    }
}
