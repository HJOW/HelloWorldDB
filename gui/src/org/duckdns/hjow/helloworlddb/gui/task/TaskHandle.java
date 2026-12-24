package org.duckdns.hjow.helloworlddb.gui.task;

/** 맡긴 작업을 취소하는 손잡이이다. */
public interface TaskHandle {
    /**
     * 취소를 요청하고 바로 돌아온다. EDT에서 불러도 된다.
     * 대기 중이면 실행하지 않고 취소로 끝낸다. 실행 중이면 등록된 취소 동작을 보내며,
     * 실제로 취소되었는지 정상 완료되었는지는 작업의 최종 결과가 정한다.
     */
    void cancel();

    boolean isDone();
}
