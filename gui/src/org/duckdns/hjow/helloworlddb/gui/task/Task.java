package org.duckdns.hjow.helloworlddb.gui.task;

/** 작업 스레드에서 실행할 일이다. 취소되어 끝났으면 CancellationException을 던진다. */
@FunctionalInterface
public interface Task<T> {
    T run(TaskContext context) throws Exception;
}
