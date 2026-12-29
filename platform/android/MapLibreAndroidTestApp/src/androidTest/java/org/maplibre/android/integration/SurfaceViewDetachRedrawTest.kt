package org.maplibre.android.integration

import android.os.SystemClock
import androidx.test.filters.LargeTest
import androidx.test.internal.runner.junit4.AndroidJUnit4ClassRunner
import org.junit.Assert
import org.junit.Test
import org.junit.runner.RunWith
import org.maplibre.android.maps.MapView.OnDidFinishRenderingFrameListener
import org.maplibre.android.maps.Style
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicInteger

/**
 * An idle SurfaceView backed map must show its content again when it is re-attached.
 *
 * Navigation libraries detach the screen below the current one and attach it again on the way back.
 * Detaching destroys the native renderer. Nothing about the map changed in the meantime, so the map
 * sends no update, and the new renderer has to draw from the last one. When the update was dropped
 * together with the renderer, the map stayed black until the user moved it.
 */
@RunWith(AndroidJUnit4ClassRunner::class)
class SurfaceViewDetachRedrawTest : SurfaceViewDetachTestBase() {
    @Test
    @LargeTest
    fun idleMapDrawsAgainAfterReattach() {
        validateTestSetup()

        val frames = AtomicInteger()
        val listener = OnDidFinishRenderingFrameListener { _: Boolean, _: Double, _: Double -> frames.incrementAndGet() }
        val styleLoaded = CountDownLatch(1)
        runOnUiThreadWithin(QUERY_TIMEOUT_MS, "loading the style", Runnable {
            mapView.addOnDidFinishRenderingFrameListener(listener)
            maplibreMap.setStyle(Style.Builder().fromJson(STYLE)) { styleLoaded.countDown() }
        })
        Assert.assertTrue("The style did not load", styleLoaded.await(FRAME_TIMEOUT_MS, TimeUnit.MILLISECONDS))

        for (cycle in 1..CYCLES) {
            awaitIdle(frames, "before detach $cycle")
            detachMapView()
            val before = frames.get()
            attachMapView()

            // No triggerRepaint() and no camera change here: the map has to draw by itself.
            val deadline = SystemClock.elapsedRealtime() + REDRAW_TIMEOUT_MS
            while (frames.get() == before && SystemClock.elapsedRealtime() < deadline) {
                SystemClock.sleep(POLL_MS)
            }
            Assert.assertTrue("The map stayed blank after re-attach $cycle", frames.get() > before)
        }

        awaitIdle(frames, "after the last re-attach")
        runOnUiThreadWithin(QUERY_TIMEOUT_MS, "removing the frame listener", Runnable {
            mapView.removeOnDidFinishRenderingFrameListener(listener)
        })
    }

    /** Waits until no frame was drawn for [IDLE_MS]. Fails if the map keeps drawing. */
    private fun awaitIdle(frames: AtomicInteger, context: String) {
        val deadline = SystemClock.elapsedRealtime() + FRAME_TIMEOUT_MS
        var last = frames.get()
        var since = SystemClock.elapsedRealtime()
        while (SystemClock.elapsedRealtime() - since < IDLE_MS) {
            Assert.assertTrue("The map does not get idle ($context)", SystemClock.elapsedRealtime() < deadline)
            SystemClock.sleep(POLL_MS)
            if (frames.get() != last) {
                last = frames.get()
                since = SystemClock.elapsedRealtime()
            }
        }
    }

    companion object {
        private const val CYCLES = 5
        private const val IDLE_MS = 1000L
        private const val POLL_MS = 50L
        private const val REDRAW_TIMEOUT_MS = 5000L

        private const val STYLE = """
            {"version": 8, "sources": {}, "layers": [
              {"id": "background", "type": "background", "paint": {"background-color": "#2e7d32"}}
            ]}"""
    }
}
