package org.duckdns.hjow.helloworlddb.gui;

import java.util.Objects;

/** 외부 시험 도구 없이 쓰는 작은 시험 도우미이다. */
public final class Check {
    /** 시험 하나이다. */
    @FunctionalInterface
    public interface Body {
        void run() throws Exception;
    }

    private static int passed;

    private Check() {
    }

    public static void test(String name, Body body) {
        try {
            body.run();
        } catch (Throwable error) {
            throw new AssertionError("실패: " + name, error);
        }
        passed++;
        System.out.println("  통과: " + name);
    }

    public static void same(Object expected, Object actual) {
        if (!Objects.equals(expected, actual)) throw new AssertionError("기대 <" + expected + ">, 실제 <" + actual + ">");
    }

    public static void yes(boolean condition, String message) {
        if (!condition) throw new AssertionError(message);
    }

    public static void finish() {
        System.out.println("PASSED " + passed);
    }
}
