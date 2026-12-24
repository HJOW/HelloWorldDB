package org.duckdns.hjow.helloworlddb.gui.task;

/** 작업의 상태 변화를 EDT에서 받는다. succeeded, failed, cancelled 중 정확히 하나가 마지막에 한 번 불린다. */
public interface TaskListener<T> {
    default void started() {
    }

    default void progress(String message) {
    }

    void succeeded(T result);

    void failed(Throwable error);

    void cancelled();
}
