package org.duckdns.hjow.helloworlddb.gui.ui;

import de.sciss.syntaxpane.SyntaxDocument;
import java.awt.Color;
import java.awt.Font;
import javax.swing.BorderFactory;
import javax.swing.JComponent;
import javax.swing.JEditorPane;
import javax.swing.JPopupMenu;
import javax.swing.JScrollPane;
import javax.swing.SwingUtilities;
import javax.swing.text.BadLocationException;
import javax.swing.text.Element;

/** SQL 편집기 탭 하나이다. 구문 강조와 줄번호는 SyntaxPane이 맡는다. 문장 실행은 15-3에서 더한다. */
final class SqlEditor {
    private final JEditorPane text = new JEditorPane();
    private final JScrollPane view = new JScrollPane(text);

    /**
     * @param caretMoved 커서가 움직였을 때 할 일
     * @param popup 오른쪽 단추 메뉴
     */
    SqlEditor(Runnable caretMoved, JPopupMenu popup) {
        text.setName("sqlEditor");
        // 구문 색은 밝은 바탕을 기준으로 골랐으므로 룩앤필이 바뀌어도 같은 바탕을 쓴다.
        text.setBackground(Color.WHITE);
        text.setForeground(Color.BLACK);
        // 줄번호는 설치할 때의 여백에 맞추므로, 룩앤필마다 다른 기본 여백 대신 고정한 여백을 먼저 정한다.
        text.setBorder(BorderFactory.createEmptyBorder(UiScale.px(2), UiScale.px(4), UiScale.px(2), UiScale.px(4)));
        // 줄번호가 스크롤 영역을 찾아 붙으므로 스크롤 영역에 넣은 뒤에 키트를 정한다.
        text.setEditorKit(new SqlKit());
        // 논리 글꼴은 한글이 없는 글꼴이라도 운영체제의 한글 글꼴로 이어서 보여 준다.
        text.setFont(new Font(Font.MONOSPACED, Font.PLAIN, UiScale.px(14)));
        text.setComponentPopupMenu(popup);
        text.addCaretListener(event -> caretMoved.run());
    }

    JComponent view() {
        return view;
    }

    /**
     * 편집기의 글이다. {@link JEditorPane#getText()}는 줄바꿈을 운영체제의 것으로 바꾸어 서버가 알려 주는 오류 위치와
     * 어긋나므로 쓰지 않는다.
     */
    String sql() {
        try {
            return text.getDocument().getText(0, text.getDocument().getLength());
        } catch (BadLocationException error) {
            throw new IllegalStateException(error);
        }
    }

    JEditorPane text() {
        return text;
    }

    /** 룩앤필이 바뀐 뒤 부른다. 오른쪽 단추 메뉴는 창에 속하지 않아 따로 바꿔야 한다. */
    void updateLook() {
        SwingUtilities.updateComponentTreeUI(text.getComponentPopupMenu());
    }

    boolean isEmpty() {
        return text.getDocument().getLength() == 0;
    }

    void undo() {
        SyntaxDocument document = (SyntaxDocument) text.getDocument();
        if (document.canUndo()) document.doUndo();
    }

    void redo() {
        SyntaxDocument document = (SyntaxDocument) text.getDocument();
        if (document.canRedo()) document.doRedo();
    }

    int line() {
        return lines().getElementIndex(text.getCaretPosition()) + 1;
    }

    /** 칸은 서버의 오류 위치와 같이 UTF-16 단위로 센다. (rdbms/docs/protocol.md) */
    int column() {
        return text.getCaretPosition() - lines().getElement(line() - 1).getStartOffset() + 1;
    }

    private Element lines() {
        return text.getDocument().getDefaultRootElement();
    }
}
