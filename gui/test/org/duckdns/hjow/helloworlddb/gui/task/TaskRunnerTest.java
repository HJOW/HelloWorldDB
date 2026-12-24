package org.duckdns.hjow.helloworlddb.gui.task;

import static org.duckdns.hjow.helloworlddb.gui.Check.same;
import static org.duckdns.hjow.helloworlddb.gui.Check.test;
import static org.duckdns.hjow.helloworlddb.gui.Check.yes;

import java.util.Arrays;
import java.util.List;
import java.util.Random;
import java.util.concurrent.CancellationException;
import java.util.concurrent.CopyOnWriteArrayList;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.RejectedExecutionException;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;
import javax.swing.SwingUtilities;

public final class TaskRunnerTest {
    /** 받은 순서대로 적고 끝을 알린다. EDT가 아닌 곳에서 불리면 기록에 남는다. */
    private static final class Recorder implements TaskListener<Object> {
        final List<String> events = new CopyOnWriteArrayList<String>();
        final CountDownLatch done = new CountDownLatch(1);

        private void add(String event) {
            events.add(SwingUtilities.isEventDispatchThread() ? event : "EDT 아님: " + event);
        }

        @Override public void started() { add("started"); }
        @Override public void progress(String message) { add("progress " + message); }
        @Override public void succeeded(Object result) { add("succeeded " + result); done.countDown(); }
        @Override public void failed(Throwable error) { add("failed " + error.getMessage()); done.countDown(); }
        @Override public void cancelled() { add("cancelled"); done.countDown(); }

        void expect(String... expected) throws InterruptedException {
            yes(done.await(10, TimeUnit.SECONDS), "작업이 끝나지 않았다: " + events);
            same(Arrays.asList(expected), events);
        }
    }

    private TaskRunnerTest() {
    }

    public static void run() {
        test("맡긴 순서대로 작업 스레드에서 실행하고 EDT로 알린다", () -> {
            TaskRunner runner = new TaskRunner("test");
            Recorder first = new Recorder();
            Recorder second = new Recorder();
            List<String> order = new CopyOnWriteArrayList<String>();
            runner.submit(context -> {
                context.progress("절반");
                Thread.sleep(30);
                order.add(Thread.currentThread().getName());
                return 1;
            }, first);
            runner.submit(context -> order.add("두 번째"), second);
            first.expect("started", "progress 절반", "succeeded 1");
            second.expect("started", "succeeded true");
            same(Arrays.asList("task-test", "두 번째"), order);
            yes(!runner.isBusy(), "끝난 작업이 남았다");
            runner.close();
            yes(runner.awaitClosed(5000), "작업 스레드가 끝나지 않았다");
        });
        test("예외와 Error가 나도 다음 작업을 실행한다", () -> {
            TaskRunner runner = new TaskRunner("test");
            Recorder failed = new Recorder();
            Recorder error = new Recorder();
            Recorder next = new Recorder();
            runner.submit(context -> { throw new java.io.IOException("끊김"); }, failed);
            runner.submit(context -> { throw new StackOverflowError("깊음"); }, error);
            runner.submit(context -> "ok", next);
            failed.expect("started", "failed 끊김");
            error.expect("started", "failed 깊음");
            next.expect("started", "succeeded ok");
            runner.close();
        });
        test("막힌 작업을 다른 스레드에서 취소하고 접속은 계속 쓴다", () -> {
            TaskRunner runner = new TaskRunner("test");
            Recorder blocked = new Recorder();
            CountDownLatch entered = new CountDownLatch(1);
            AtomicInteger calls = new AtomicInteger();
            TaskHandle handle = runner.submit(context -> {
                CountDownLatch released = new CountDownLatch(1);
                context.onCancel(() -> { calls.incrementAndGet(); released.countDown(); });
                entered.countDown();
                released.await();
                yes(context.isCancelRequested(), "취소 요청이 보이지 않는다");
                throw new CancellationException();
            }, blocked);
            entered.await();
            SwingUtilities.invokeAndWait(handle::cancel);
            blocked.expect("started", "cancelled");
            handle.cancel(); // 끝난 뒤의 취소는 아무 일도 하지 않는다.
            Recorder next = new Recorder();
            runner.submit(context -> "ok", next);
            next.expect("started", "succeeded ok");
            same(1, calls.get());
            runner.close();
        });
        test("취소 동작을 등록하기 전에 온 취소도 전달한다", () -> {
            TaskRunner runner = new TaskRunner("test");
            Recorder recorder = new Recorder();
            CountDownLatch entered = new CountDownLatch(1);
            CountDownLatch requested = new CountDownLatch(1);
            TaskHandle handle = runner.submit(context -> {
                entered.countDown();
                requested.await();
                CountDownLatch released = new CountDownLatch(1);
                context.onCancel(released::countDown);
                released.await();
                throw new CancellationException();
            }, recorder);
            entered.await();
            handle.cancel();
            requested.countDown();
            recorder.expect("started", "cancelled");
            runner.close();
        });
        test("취소보다 먼저 완료된 작업은 성공으로, 실패한 작업은 실패로 끝난다", () -> {
            TaskRunner runner = new TaskRunner("test");
            for (boolean fail : new boolean[] {false, true}) {
                Recorder recorder = new Recorder();
                CountDownLatch entered = new CountDownLatch(1);
                CountDownLatch sent = new CountDownLatch(1);
                TaskHandle handle = runner.submit(context -> {
                    context.onCancel(() -> { sent.countDown(); throw new java.io.IOException("취소 전송 실패"); });
                    entered.countDown();
                    sent.await();
                    if (fail) throw new java.io.IOException("제약 위반");
                    return "ok";
                }, recorder);
                entered.await();
                handle.cancel();
                recorder.expect("started", fail ? "failed 제약 위반" : "succeeded ok");
            }
            runner.close();
        });
        test("기다리는 작업은 실행하지 않고 취소한다", () -> {
            TaskRunner runner = new TaskRunner("test");
            CountDownLatch release = new CountDownLatch(1);
            Recorder first = new Recorder();
            Recorder queued = new Recorder();
            AtomicInteger ran = new AtomicInteger();
            runner.submit(context -> { release.await(); return 1; }, first);
            TaskHandle handle = runner.submit(context -> ran.incrementAndGet(), queued);
            handle.cancel();
            queued.expect("cancelled");
            yes(handle.isDone(), "취소한 작업이 끝나지 않았다");
            release.countDown();
            first.expect("started", "succeeded 1");
            same(0, ran.get());
            runner.close();
        });
        test("닫으면 남은 작업을 모두 취소하고 새 작업을 거부한다", () -> {
            TaskRunner runner = new TaskRunner("test");
            Recorder running = new Recorder();
            Recorder queued = new Recorder();
            CountDownLatch entered = new CountDownLatch(1);
            runner.submit(context -> {
                CountDownLatch released = new CountDownLatch(1);
                context.onCancel(released::countDown);
                entered.countDown();
                released.await();
                throw new CancellationException();
            }, running);
            runner.submit(context -> 1, queued);
            entered.await();
            runner.close();
            running.expect("started", "cancelled");
            queued.expect("cancelled");
            yes(runner.awaitClosed(5000), "작업 스레드가 끝나지 않았다");
            try {
                runner.submit(context -> 1, new Recorder());
                throw new AssertionError("닫힌 뒤의 작업을 받았다");
            } catch (RejectedExecutionException expected) {
                // 기대한 결과
            }
        });
        test("취소에 응답하지 않는 작업은 제한 시간 뒤에 알린다", () -> {
            TaskRunner runner = new TaskRunner("test");
            CountDownLatch entered = new CountDownLatch(1);
            CountDownLatch release = new CountDownLatch(1);
            Recorder recorder = new Recorder();
            runner.submit(context -> { entered.countDown(); release.await(); return 1; }, recorder);
            entered.await();
            runner.close();
            yes(!runner.awaitClosed(50), "끝나지 않은 작업을 끝났다고 했다");
            release.countDown();
            recorder.expect("started", "succeeded 1");
        });
        test("취소와 완료가 겹쳐도 끝은 정확히 한 번 알린다", () -> {
            TaskRunner runner = new TaskRunner("test");
            Random random = new Random(7);
            for (int round = 0; round < 2000; round++) {
                Recorder recorder = new Recorder();
                int spin = random.nextInt(3000);
                TaskHandle handle = runner.submit(context -> {
                    context.onCancel(() -> { });
                    for (int i = 0; i < 1000; i++) if (context.isCancelRequested()) throw new CancellationException();
                    return "ok";
                }, recorder);
                for (int i = 0; i < spin; i++) handle.isDone();
                handle.cancel();
                yes(recorder.done.await(10, TimeUnit.SECONDS), "끝나지 않았다");
                SwingUtilities.invokeAndWait(() -> { });
                int ends = 0;
                for (String event : recorder.events) if (!event.equals("started")) ends++;
                same(1, ends);
            }
            yes(!runner.isBusy(), "끝난 작업이 남았다");
            runner.close();
        });
    }
}
