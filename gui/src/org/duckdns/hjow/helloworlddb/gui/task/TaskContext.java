package org.duckdns.hjow.helloworlddb.gui.task;

/** 실행 중인 작업이 진행 상황을 알리고 취소 방법을 등록하는 통로이다. */
public interface TaskContext {
    /** 취소를 요청받았는지이다. 여러 단계로 된 작업은 단계 사이에서 확인한다. */
    boolean isCancelRequested();

    /** 진행 상황을 EDT의 수신자에게 전한다. */
    void progress(String message);

    /**
     * 막혀 있는 호출을 푸는 방법(예: Statement.cancel)을 등록한다. 다른 스레드에서 불린다.
     * 이미 취소를 요청받았으면 곧바로 부른다. null이면 등록을 지운다.
     * 작업이 끝나는 순간과 겹쳐 불릴 수 있으므로 접속 전체가 아니라 이 작업에만 미치는 동작이어야 한다.
     */
    void onCancel(CancelAction action);

    /** 취소를 보내는 동작이다. */
    @FunctionalInterface
    interface CancelAction {
        void cancel() throws Exception;
    }
}
