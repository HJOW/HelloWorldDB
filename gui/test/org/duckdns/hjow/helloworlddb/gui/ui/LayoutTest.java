package org.duckdns.hjow.helloworlddb.gui.ui;

import static org.duckdns.hjow.helloworlddb.gui.Check.same;
import static org.duckdns.hjow.helloworlddb.gui.Check.test;

import de.sciss.syntaxpane.SyntaxDocument;
import de.sciss.syntaxpane.Token;
import java.awt.Dimension;
import java.awt.Rectangle;
import java.util.Arrays;
import java.util.Iterator;
import javax.swing.UIManager.LookAndFeelInfo;

/** 창을 띄우지 않고 배치, 배율, 룩앤필 선택, SQL 구문 분석을 확인한다. */
public final class LayoutTest {
    private LayoutTest() {
    }

    public static void run() {
        test("자바 8에서만 화면 해상도로 배율을 구한다", () -> {
            same(1.5, UiScale.detect("1.8", "Windows 10", 144));
            same(1.0, UiScale.detect("1.8", "Windows 10", 72));
            same(1.0, UiScale.detect("17", "Windows 11", 144));
            same(1.0, UiScale.detect("1.8", "Mac OS X", 144));
            same(2.0, UiScale.choose("2", 1));
            same(1.25, UiScale.choose("abc", 1.25));
            same(1.0, UiScale.choose("NaN", 1.25));
            same(4.0, UiScale.choose("100", 1));
        });
        test("창 위치 복원", () -> {
            Rectangle primary = new Rectangle(0, 0, 1920, 1040);
            Rectangle left = new Rectangle(-1280, 0, 1280, 1024);
            Dimension minimum = new Dimension(480, 320);
            Rectangle saved = new Rectangle(-1000, 50, 800, 600);
            same(saved, MainWindow.place(saved, saved.getSize(), minimum, Arrays.asList(primary, left), primary));
            // 왼쪽 모니터를 뗀 경우
            same(new Rectangle(560, 220, 800, 600), MainWindow.place(saved, saved.getSize(), minimum, Arrays.asList(primary), primary));
            // 처음 실행하고 화면이 작은 경우
            same(new Rectangle(0, 0, 1024, 700), MainWindow.place(null, new Dimension(1100, 720), minimum, Arrays.asList(primary), new Rectangle(0, 0, 1024, 700)));
            same(new Rectangle(720, 360, 480, 320), MainWindow.place(null, new Dimension(-5, 0), minimum, Arrays.asList(primary), primary));
        });
        test("설치된 룩앤필만 고르고 기본은 Nimbus이다", () -> {
            LookAndFeelInfo metal = new LookAndFeelInfo("Metal", "a.Metal");
            LookAndFeelInfo nimbus = new LookAndFeelInfo("Nimbus", "a.Nimbus");
            LookAndFeelInfo[] installed = {metal, nimbus};
            same(nimbus, Theme.choose(null, installed));
            same(metal, Theme.choose("a.Metal", installed));
            same(nimbus, Theme.choose("evil.Class", installed));
            same(metal, Theme.choose(null, new LookAndFeelInfo[] {metal}));
        });
        test("편집기의 글은 줄바꿈을 바꾸지 않는다", () -> javax.swing.SwingUtilities.invokeAndWait(() -> {
            SqlEditor editor = new SqlEditor(() -> { }, new javax.swing.JPopupMenu());
            editor.text().setText("a\r\nb\nc");
            same("a\nb\nc", editor.sql());
            editor.text().setCaretPosition(4);
            same(3, editor.line());
            same(1, editor.column());
        }));
        test("SQL 구문을 HelloWorldDB의 문법대로 나눈다", () -> {
            same("KEYWORD[SELECT] NUMBER[1] KEYWORD[from] IDENTIFIER[한글] COMMENT[-- it's]", tokens("SELECT 1 from 한글 -- it's"));
            same("KEYWORD[CREATE] KEYWORD[view] IDENTIFIER[V] KEYWORD[AS] KEYWORD[SELECT] KEYWORD[OFFSET]", tokens("CREATE view V AS SELECT OFFSET"));
            // 역슬래시는 보통 글자이다.
            same("STRING['C:\\'] OPERATOR[,] IDENTIFIER[A] KEYWORD[FROM]", tokens("'C:\\', A FROM"));
            // 따옴표 두 개, 여러 줄 문자열, 주석 안의 따옴표
            same("STRING['a''b\nc'] KEYWORD[AS] STRING[\"x\\\"] COMMENT[/* ' */] KEYWORD[NULL]", tokens("'a''b\nc' AS \"x\\\" /* ' */ NULL"));
            same("KEYWORD[SELECT]", tokens("SELECT 'abc"));
            for (String odd : new String[] {"", "/*", "/* *", "--", "'", "\\", "-", "/", "\uD83D\uDE00 '\uD83D"}) tokens(odd);
        });
    }

    private static String tokens(String sql) throws Exception {
        SyntaxDocument document = (SyntaxDocument) new SqlKit().createDefaultDocument();
        document.insertString(0, sql, null);
        StringBuilder result = new StringBuilder();
        for (Iterator<Token> i = document.getTokens(0, sql.length()); i.hasNext();) {
            Token token = i.next();
            result.append(result.length() == 0 ? "" : " ").append(token.type).append('[').append(token.getString(document)).append(']');
        }
        return result.toString();
    }
}
