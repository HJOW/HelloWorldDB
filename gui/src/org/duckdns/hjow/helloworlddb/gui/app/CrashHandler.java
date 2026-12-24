package org.duckdns.hjow.helloworlddb.gui.app;

import java.util.concurrent.atomic.AtomicBoolean;
import java.util.function.Consumer;
import javax.swing.SwingUtilities;

/** 처리되지 않은 예외를 기록하고 한 번에 하나씩 화면에 알린다. */
public final class CrashHandler implements Thread.UncaughtExceptionHandler {
    private final Consumer<Throwable> display;
    private final AtomicBoolean showing = new AtomicBoolean();

    /** @param display EDT에서 불리며, 사용자가 확인할 때까지 돌아오지 않는 표시 동작 */
    public CrashHandler(Consumer<Throwable> display) {
        this.display = display;
    }

    @Override
    public void uncaughtException(Thread thread, Throwable error) {
        AppLog.error("Uncaught exception in thread " + thread.getName(), error);
        // 그리기 오류처럼 되풀이되는 예외가 대화 상자를 끝없이 쌓지 않게 한다. 기록은 모두 남는다.
        if (!showing.compareAndSet(false, true)) return;
        SwingUtilities.invokeLater(() -> {
            try {
                display.accept(error);
            } catch (RuntimeException displayError) {
                AppLog.error("Cannot show the error dialog", displayError);
            } finally {
                showing.set(false);
            }
        });
    }
}
