package org.duckdns.hjow.helloworlddb.gui.ui;

import de.sciss.syntaxpane.DefaultSyntaxKit;
import de.sciss.syntaxpane.Lexer;
import de.sciss.syntaxpane.Token;
import de.sciss.syntaxpane.TokenType;
import de.sciss.syntaxpane.lexers.SqlLexer;
import java.util.Arrays;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Set;
import javax.swing.JEditorPane;
import javax.swing.text.Element;
import javax.swing.text.Segment;
import javax.swing.text.View;

/** HelloWorldDB의 문법에 맞춘 SyntaxPane의 SQL 편집 키트이다. 색과 줄번호 설정은 sqlkit/config.properties에 있다. */
final class SqlKit extends DefaultSyntaxKit {
    private static final long serialVersionUID = 1L;

    /** SyntaxPane의 SQL 어휘 분석기가 모르는 단어이다. 앞의 두 줄은 서버의 예약어(rdbms/src/sql/parser.ts)이다. */
    private static final Set<String> MORE_KEYWORDS = new HashSet<String>(Arrays.asList(
            "ANY", "CAST", "CURRENT_DATE", "CURRENT_TIME", "CURRENT_TIMESTAMP", "CURRENT_USER", "ESCAPE", "EXCEPT",
            "FULL", "INTERSECT", "LOCALTIME", "LOCALTIMESTAMP", "OFFSET", "SOME",
            "ACTION", "AUTOCOMMIT", "BOOLEAN", "CONTENTS", "DATAFILE", "FIRST", "IDENTIFIED", "INCLUDING", "LAST",
            "NATIONAL", "NCHAR", "NEXT", "NO", "NULLS", "NVARCHAR", "NVL", "ONLY", "PRIVILEGES", "ROW", "ROWS",
            "SAVEPOINT", "START", "TIME", "TIMESTAMP", "TRANSACTION", "VIEW", "WORK", "ZONE"));

    SqlKit() {
        super(new HwdbLexer());
    }

    @Override
    public View create(Element element) {
        return new SqlView(element, getConfig());
    }

    /** 오른쪽 단추 메뉴는 화면 언어에 맞추어 {@link SqlEditor}가 만든다. */
    @Override
    public void addPopupMenu(JEditorPane pane) {
    }

    /** SyntaxPane의 분석기를 쓰되, 앞에서 글을 다듬고 뒤에서 키워드를 보탠다. */
    private static final class HwdbLexer implements Lexer {
        private final SqlLexer lexer = new SqlLexer();

        @Override
        public void parse(Segment segment, int offset, List<Token> tokens) {
            char[] text = Arrays.copyOfRange(segment.array, segment.offset, segment.offset + segment.count);
            maskQuoted(text);
            lexer.parse(new Segment(text, 0, text.length), offset, tokens);
            for (int i = 0; i < tokens.size(); i++) {
                Token token = tokens.get(i);
                if (token.type == TokenType.IDENTIFIER && MORE_KEYWORDS.contains(
                        new String(text, token.start - offset, token.length).toUpperCase(Locale.ROOT))) {
                    tokens.set(i, new Token(TokenType.KEYWORD, token.start, token.length));
                }
            }
        }
    }

    /**
     * 따옴표 안의 역슬래시와 줄바꿈을 공백으로 바꾼다. SyntaxPane은 역슬래시를 이스케이프로 보고 줄이 바뀌면 문자열을
     * 끝내지만, HelloWorldDB에서 역슬래시는 보통 글자이고 문자열은 여러 줄에 걸칠 수 있다. 길이는 바뀌지 않는다.
     */
    private static void maskQuoted(char[] text) {
        for (int i = 0; i < text.length; i++) {
            char next = i + 1 < text.length ? text[i + 1] : 0;
            if (text[i] == '-' && next == '-') {
                while (i < text.length && text[i] != '\n') i++;
            } else if (text[i] == '/' && next == '*') {
                for (i += 2; i + 1 < text.length && !(text[i] == '*' && text[i + 1] == '/'); i++) { }
                i++;
            } else if (text[i] == '\'' || text[i] == '"') {
                char quote = text[i];
                for (i++; i < text.length && text[i] != quote; i++) {
                    if (text[i] == '\\' || text[i] == '\n') text[i] = ' ';
                }
            }
        }
    }
}
