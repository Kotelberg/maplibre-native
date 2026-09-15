package org.maplibre.android.maps.renderer.surfaceview;

import org.junit.Test;

import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicReference;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

public class MapLibreSurfaceViewRenderThreadTest {

  @Test
  public void windowResizeReturnsAfterRenderThreadAcknowledges() throws InterruptedException {
    MapLibreSurfaceView.RenderThreadManager renderThreadManager =
      new MapLibreSurfaceView.RenderThreadManager();
    StalledRenderThread renderThread = new StalledRenderThread(renderThreadManager);
    AtomicReference<Throwable> resizeFailure = new AtomicReference<>();
    Thread resizeCaller = resizeCaller(renderThread, resizeFailure);

    resizeCaller.start();
    boolean waitedForAcknowledgement = renderThread.acknowledgeResize(resizeCaller, 1000);
    resizeCaller.join(1000);

    assertEquals(320, renderThread.width);
    assertEquals(240, renderThread.height);
    assertTrue("The resize caller must wait for render acknowledgement", waitedForAcknowledgement);
    assertFalse("The resize caller must return after render acknowledgement", resizeCaller.isAlive());
    assertNull("The resize caller must not fail", resizeFailure.get());
  }

  @Test
  public void windowResizeStopsWaitingWhenRenderThreadDoesNotRespond() throws InterruptedException {
    MapLibreSurfaceView.RenderThreadManager renderThreadManager =
      new MapLibreSurfaceView.RenderThreadManager();
    StalledRenderThread renderThread = new StalledRenderThread(renderThreadManager);
    AtomicReference<Throwable> resizeFailure = new AtomicReference<>();
    Thread resizeCaller = resizeCaller(renderThread, resizeFailure);

    resizeCaller.start();
    resizeCaller.join(MapLibreSurfaceView.RenderThread.MAXIMUM_WAIT_FOR_RENDER_COMPLETION_MS + 1000);
    boolean returnedBeforeDeadline = !resizeCaller.isAlive();

    renderThread.releaseResizeWait();
    resizeCaller.join(1000);

    assertTrue("A stalled renderer must not block the resize caller indefinitely", returnedBeforeDeadline);
    assertFalse("The resize caller must exit after test cleanup", resizeCaller.isAlive());
    assertNull("The resize caller must not fail", resizeFailure.get());
    assertEquals(320, renderThread.width);
    assertEquals(240, renderThread.height);
    assertTrue(renderThread.sizeChanged);
    assertTrue(renderThread.requestRender);
  }

  private Thread resizeCaller(StalledRenderThread renderThread, AtomicReference<Throwable> resizeFailure) {
    Thread resizeCaller = new Thread(() -> {
      try {
        renderThread.onWindowResize(320, 240);
      } catch (Throwable throwable) {
        resizeFailure.set(throwable);
      }
    });
    resizeCaller.setDaemon(true);
    return resizeCaller;
  }

  private static class StalledRenderThread extends MapLibreSurfaceView.RenderThread {

    StalledRenderThread(MapLibreSurfaceView.RenderThreadManager renderThreadManager) {
      super(renderThreadManager);
      hasSurface = true;
    }

    @Override
    protected void guardedRun() {
      // The thread is never started. The test exercises a renderer that cannot acknowledge the resize.
    }

    boolean acknowledgeResize(Thread resizeCaller, long timeoutMs) throws InterruptedException {
      long deadlineNanos = System.nanoTime() + TimeUnit.MILLISECONDS.toNanos(timeoutMs);
      synchronized (renderThreadManager) {
        while ((width != 320 || height != 240) && System.nanoTime() < deadlineNanos) {
          long remainingNanos = deadlineNanos - System.nanoTime();
          renderThreadManager.wait(Math.max(1, TimeUnit.NANOSECONDS.toMillis(remainingNanos)));
        }

        boolean receivedResize = width == 320 && height == 240;
        boolean waitedForAcknowledgement = receivedResize && resizeCaller.isAlive();
        if (receivedResize) {
          renderComplete = true;
          renderThreadManager.notifyAll();
        }
        return waitedForAcknowledgement;
      }
    }

    void releaseResizeWait() {
      synchronized (renderThreadManager) {
        paused = true;
        renderThreadManager.notifyAll();
      }
    }
  }
}
