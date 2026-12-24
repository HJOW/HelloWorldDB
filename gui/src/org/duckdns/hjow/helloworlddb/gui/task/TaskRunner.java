package org.duckdns.hjow.helloworlddb.gui.task;

import java.util.ArrayList;
import java.util.HashSet;
import java.util.Set;
import java.util.concurrent.CancellationException;
import java.util.concurrent.Executor;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.RejectedExecutionException;
import java.util.concurrent.ThreadFactory;
import java.util.concurrent.TimeUnit;
import javax.swing.SwingUtilities;
import org.duckdns.hjow.helloworlddb.gui.app.AppLog;

/**
 * 접속 하나의 작업을 전용 스레드에서 맡긴 순서대로 실행한다.
 * 취소는 실행 스레드가 막혀 있어도 보낼 수 있도록 별도 스레드를 쓰고, 결과는 EDT로 전한다.
 */
public final class TaskRunner {
    private enum State { QUEUED, RUNNING, DONE }

    private final ExecutorService worker;
    private final ExecutorService canceller;
    private final Executor events;
    private final Set<Job<?>> active = new HashSet<Job<?>>();
    private boolean closed;

    public TaskRunner(String name) {
        this(name, SwingUtilities::invokeLater);
    }

    TaskRunner(String name, Executor events) {
        this.events = events;
        worker = Executors.newSingleThreadExecutor(daemon("task-" + name));
        canceller = Executors.newSingleThreadExecutor(daemon("cancel-" + name));
    }

    // 응답 없는 서버를 기다리는 스레드가 프로그램 종료를 막지 않도록 데몬 스레드로 둔다.
    private static ThreadFactory daemon(String name) {
        return runnable -> {
            Thread thread = new Thread(runnable, name);
            thread.setDaemon(true);
            return thread;
        };
    }

    /** 작업을 줄에 넣는다. 닫힌 뒤에는 RejectedExecutionException이다. */
    public <T> TaskHandle submit(Task<T> task, TaskListener<T> listener) {
        Job<T> job = new Job<T>(task, listener);
        synchronized (active) {
            if (closed) throw new RejectedExecutionException("The task runner is closed.");
            active.add(job);
            worker.execute(job);
        }
        return job;
    }

    /** 실행 중이거나 기다리는 작업이 있는지이다. */
    public boolean isBusy() {
        synchronized (active) {
            return !active.isEmpty();
        }
    }

    /** 새 작업을 막고 남은 작업에 취소를 요청한 뒤 바로 돌아온다. */
    public void close() {
        ArrayList<Job<?>> remaining;
        synchronized (active) {
            if (closed) return;
            closed = true;
            worker.shutdown();
            remaining = new ArrayList<Job<?>>(active);
        }
        for (Job<?> job : remaining) job.cancel();
    }

    /** 닫은 뒤 작업 스레드가 끝나기를 기다린다. 시간을 막으므로 EDT에서 부르지 않는다. */
    public boolean awaitClosed(long timeoutMs) throws InterruptedException {
        boolean finished = worker.awaitTermination(timeoutMs, TimeUnit.MILLISECONDS);
        canceller.shutdown();
        return finished;
    }

    private final class Job<T> implements Runnable, TaskHandle, TaskContext {
        private final Task<T> task;
        private final TaskListener<T> listener;
        private State state = State.QUEUED;
        private boolean cancelRequested;
        /** 요청했지만 아직 취소 동작을 부르지 않았다. */
        private boolean cancelPending;
        private CancelAction action;

        Job(Task<T> task, TaskListener<T> listener) {
            this.task = task;
            this.listener = listener;
        }

        @Override
        public void run() {
            synchronized (this) {
                if (state != State.QUEUED) return;
                state = State.RUNNING;
                events.execute(listener::started);
            }
            try {
                T result = task.run(this);
                finish(() -> listener.succeeded(result));
            } catch (CancellationException cancelled) {
                finish(listener::cancelled);
            } catch (Throwable error) {
                // 작업 하나의 실패가 접속의 작업 스레드를 없애지 않게 모두 수신자에게 넘긴다.
                finish(() -> listener.failed(error));
            }
        }

        /** 끝 상태를 한 번만 알린다. 진행 알림이 뒤에 오지 않도록 잠금 안에서 줄에 넣는다. */
        private void finish(Runnable event) {
            synchronized (this) {
                if (state == State.DONE) return;
                state = State.DONE;
                action = null;
                events.execute(event);
            }
            synchronized (active) {
                active.remove(this);
            }
        }

        @Override
        public void cancel() {
            boolean queued;
            synchronized (this) {
                if (state == State.DONE) return;
                cancelRequested = true;
                cancelPending = true;
                queued = state == State.QUEUED;
                // 줄에 있던 작업은 여기서 끝난다. 상태를 바로 바꾸므로 작업 스레드가 이어서 시작하지 못한다.
                if (queued) finish(listener::cancelled);
            }
            if (!queued) sendCancel();
        }

        private void sendCancel() {
            try {
                canceller.execute(this::runCancelAction);
            } catch (RejectedExecutionException error) {
                // 종료 대기까지 끝난 뒤의 취소이다. 보낼 곳이 없다.
            }
        }

        private void runCancelAction() {
            CancelAction current;
            synchronized (this) {
                if (state != State.RUNNING || !cancelPending || action == null) return;
                cancelPending = false;
                current = action;
            }
            try {
                current.cancel();
            } catch (Exception error) {
                AppLog.warn("Cannot send a cancel request", error);
            }
        }

        @Override
        public synchronized boolean isDone() {
            return state == State.DONE;
        }

        @Override
        public synchronized boolean isCancelRequested() {
            return cancelRequested;
        }

        @Override
        public synchronized void progress(String message) {
            if (state == State.RUNNING) events.execute(() -> listener.progress(message));
        }

        @Override
        public synchronized void onCancel(CancelAction newAction) {
            action = newAction;
            if (cancelPending && newAction != null) sendCancel();
        }
    }
}
