package org.duckdns.hjow.helloworlddb.gui;

import java.nio.file.Paths;
import org.duckdns.hjow.helloworlddb.gui.app.AppLog;
import org.duckdns.hjow.helloworlddb.gui.app.AppTest;
import org.duckdns.hjow.helloworlddb.gui.task.TaskRunnerTest;
import org.duckdns.hjow.helloworlddb.gui.ui.LayoutTest;

/** 창을 띄우지 않는 시험의 시작점이다. */
public final class UnitTest {
    private UnitTest() {
    }

    public static void main(String[] arguments) {
        AppLog.open(Paths.get(System.getProperty("hwdb.gui.home"), "logs"));
        AppTest.run();
        TaskRunnerTest.run();
        LayoutTest.run();
        Check.finish();
        System.exit(0);
    }
}
