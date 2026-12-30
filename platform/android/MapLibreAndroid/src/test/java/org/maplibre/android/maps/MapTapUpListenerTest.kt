package org.maplibre.android.maps

import android.graphics.PointF
import android.os.Looper
import android.os.SystemClock
import android.view.MotionEvent
import android.view.ViewConfiguration
import org.junit.Assert.assertEquals
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.maplibre.android.BaseTest
import org.maplibre.android.geometry.LatLng
import org.maplibre.android.maps.MapLibreMap.OnMapClickListener
import org.maplibre.android.maps.MapLibreMap.OnMapLongClickListener
import org.maplibre.android.maps.MapLibreMap.OnMapTapUpListener
import org.mockito.ArgumentMatchers.any
import org.mockito.Mockito.mock
import org.mockito.Mockito.`when`
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.Shadows.shadowOf
import java.time.Duration

/** Sends touches through the framework's gesture detector and records the callbacks in their order. */
@RunWith(RobolectricTestRunner::class)
class MapTapUpListenerTest : BaseTest() {
    private val doubleTapTimeout = ViewConfiguration.getDoubleTapTimeout().toLong()
    private val events = mutableListOf<String>()
    private val annotationManager = mock(AnnotationManager::class.java)
    private lateinit var detector: MapGestureDetector
    private var downTime = 0L

    private val tapUpListener = object : OnMapTapUpListener {
        override fun onMapTapUp(point: LatLng) {
            events += "up ${point.latitude.toInt()},${point.longitude.toInt()}"
        }

        override fun onMapTapCanceled() {
            events += "canceled"
        }
    }

    @Before
    fun setUp() {
        val projection = mock(Projection::class.java)
        `when`(projection.fromScreenLocation(any(PointF::class.java) ?: PointF())).thenAnswer {
            val point = it.getArgument<PointF>(0)
            LatLng(point.x.toDouble(), point.y.toDouble())
        }
        detector = MapGestureDetector(
            RuntimeEnvironment.getApplication(),
            mock(Transform::class.java),
            projection,
            mock(UiSettings::class.java),
            annotationManager,
            mock(CameraChangeDispatcher::class.java)
        )
        detector.addOnMapClickListener(
            OnMapClickListener {
                events += "click ${it.latitude.toInt()},${it.longitude.toInt()}"
                false
            }
        )
        detector.addOnMapLongClickListener(
            OnMapLongClickListener {
                events += "long click"
                false
            }
        )
        detector.addOnMapTapUpListener(tapUpListener)
    }

    @Test
    fun tap_isReportedBeforeTheDoubleTapTimeout() {
        tap(10f, 20f)
        assertEquals(listOf("up 10,20"), events)

        idle(doubleTapTimeout)
        assertEquals(listOf("up 10,20", "click 10,20"), events)
    }

    @Test
    fun tap_hasThePointOfTheClickWhenTheFingerMovesALittle() {
        touch(MotionEvent.ACTION_DOWN, 10f, 20f)
        touch(MotionEvent.ACTION_MOVE, 12f, 20f)
        touch(MotionEvent.ACTION_UP, 12f, 20f)
        idle(doubleTapTimeout)
        assertEquals(listOf("up 10,20", "click 10,20"), events)
    }

    @Test
    fun heldTap_hasThePointOfTheClickAndComesFirst() {
        touch(MotionEvent.ACTION_DOWN, 10f, 20f)
        idle(doubleTapTimeout + 50)
        touch(MotionEvent.ACTION_MOVE, 12f, 20f)
        touch(MotionEvent.ACTION_UP, 12f, 20f)
        idle(doubleTapTimeout)
        assertEquals(listOf("up 12,20", "click 12,20"), events)
    }

    @Test
    fun doubleTap_cancelsTheFirstTapWhenTheSecondFingerGoesDown() {
        tap(10f, 20f)
        idle(100)
        touch(MotionEvent.ACTION_DOWN, 10f, 20f)
        assertEquals(listOf("up 10,20", "canceled"), events)

        touch(MotionEvent.ACTION_UP, 10f, 20f)
        idle(doubleTapTimeout)
        assertEquals(listOf("up 10,20", "canceled"), events)
    }

    @Test
    fun secondTapFarAway_cancelsTheFirstAndIsATapOfItsOwn() {
        tap(10f, 20f)
        idle(100)
        tap(80f, 900f)
        idle(doubleTapTimeout)
        assertEquals(listOf("up 10,20", "canceled", "up 80,900", "click 80,900"), events)
    }

    @Test
    fun dragAfterATap_cancelsTheTap() {
        tap(10f, 20f)
        idle(100)
        drag()
        idle(doubleTapTimeout)
        assertEquals(listOf("up 10,20", "canceled"), events)
    }

    @Test
    fun drag_isNotReported() {
        drag()
        idle(doubleTapTimeout)
        assertEquals(emptyList<String>(), events)
    }

    @Test
    fun longPress_isNotReported() {
        touch(MotionEvent.ACTION_DOWN, 10f, 20f)
        idle(2000)
        touch(MotionEvent.ACTION_UP, 10f, 20f)
        idle(doubleTapTimeout)
        assertEquals(listOf("long click"), events)
    }

    @Test
    fun twoFingers_areNotReported() {
        touch(MotionEvent.ACTION_DOWN, 10f, 20f)
        touch(MotionEvent.ACTION_POINTER_DOWN or (1 shl MotionEvent.ACTION_POINTER_INDEX_SHIFT), 10f, 20f, 300f, 20f)
        touch(MotionEvent.ACTION_POINTER_UP or (1 shl MotionEvent.ACTION_POINTER_INDEX_SHIFT), 10f, 20f, 300f, 20f)
        touch(MotionEvent.ACTION_UP, 10f, 20f)
        idle(doubleTapTimeout)
        assertEquals(emptyList<String>(), events)
    }

    @Test
    fun canceledTouch_isNotReported() {
        touch(MotionEvent.ACTION_DOWN, 10f, 20f)
        touch(MotionEvent.ACTION_CANCEL, 10f, 20f)
        idle(doubleTapTimeout)
        assertEquals(emptyList<String>(), events)
    }

    @Test
    fun tapHandledByAMarker_isCanceled() {
        `when`(annotationManager.onTap(any(PointF::class.java) ?: PointF())).thenReturn(true)
        tap(10f, 20f)
        idle(doubleTapTimeout)
        assertEquals(listOf("up 10,20", "canceled"), events)
    }

    @Test
    fun touchAfterTheClick_doesNotCancelAnything() {
        tap(10f, 20f)
        idle(doubleTapTimeout)
        drag()
        assertEquals(listOf("up 10,20", "click 10,20"), events)
    }

    @Test
    fun withoutAListener_onlyTheClickComes() {
        detector.removeOnMapTapUpListener(tapUpListener)
        tap(10f, 20f)
        assertEquals(emptyList<String>(), events)
        idle(doubleTapTimeout)
        assertEquals(listOf("click 10,20"), events)
    }

    private fun tap(x: Float, y: Float) {
        touch(MotionEvent.ACTION_DOWN, x, y)
        idle(30)
        touch(MotionEvent.ACTION_UP, x, y)
    }

    private fun drag() {
        touch(MotionEvent.ACTION_DOWN, 10f, 20f)
        for (step in 1..10) {
            idle(10)
            touch(MotionEvent.ACTION_MOVE, 10f + 40f * step, 20f)
        }
        touch(MotionEvent.ACTION_UP, 410f, 20f)
    }

    private fun idle(milliseconds: Long) =
        shadowOf(Looper.getMainLooper()).idleFor(Duration.ofMillis(milliseconds))

    private fun touch(action: Int, vararg xy: Float) {
        val now = SystemClock.uptimeMillis()
        if (action == MotionEvent.ACTION_DOWN) downTime = now
        val count = xy.size / 2
        val properties = Array(count) { index ->
            MotionEvent.PointerProperties().apply {
                id = index
                toolType = MotionEvent.TOOL_TYPE_FINGER
            }
        }
        val coordinates = Array(count) { index ->
            MotionEvent.PointerCoords().apply {
                x = xy[2 * index]
                y = xy[2 * index + 1]
                pressure = 1f
                size = 1f
            }
        }
        val event = MotionEvent.obtain(downTime, now, action, count, properties, coordinates, 0, 0, 1f, 1f, 0, 0, 0, 0)
        detector.onTouchEvent(event)
        event.recycle()
    }
}
