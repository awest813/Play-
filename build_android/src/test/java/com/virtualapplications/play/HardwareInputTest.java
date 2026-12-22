package com.virtualapplications.play;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import android.view.KeyEvent;

import org.junit.Test;

public class HardwareInputTest
{
	private static class Pad implements HardwareInput.Output
	{
		final boolean[] buttons = new boolean[InputManagerConstants.MAX];
		final float[] axes = new float[InputManagerConstants.MAX];

		@Override
		public void setButtonState(int button, boolean pressed)
		{
			buttons[button] = pressed;
		}

		@Override
		public void setAxisState(int axis, float value)
		{
			axes[axis] = value;
		}
	}

	private final Pad pad = new Pad();
	private final HardwareInput input = new HardwareInput(pad);

	@Test
	public void keyboardPressesButtons()
	{
		assertTrue(input.onKey(KeyEvent.KEYCODE_Z, true, false));
		assertTrue(pad.buttons[InputManagerConstants.BUTTON_CROSS]);
		assertTrue(input.onKey(KeyEvent.KEYCODE_Z, false, false));
		assertFalse(pad.buttons[InputManagerConstants.BUTTON_CROSS]);
		assertFalse(input.onKey(KeyEvent.KEYCODE_Q, true, false));
	}

	@Test
	public void shortcutsAreLeftAlone()
	{
		assertFalse(input.onKey(KeyEvent.KEYCODE_S, true, true));
		assertFalse(input.onKey(KeyEvent.KEYCODE_S, false, true));
		assertFalse(pad.buttons[InputManagerConstants.BUTTON_TRIANGLE]);
		//Released while a modifier is down
		input.onKey(KeyEvent.KEYCODE_S, true, false);
		assertTrue(input.onKey(KeyEvent.KEYCODE_S, false, true));
		assertFalse(pad.buttons[InputManagerConstants.BUTTON_TRIANGLE]);
	}

	@Test
	public void keysMoveSticks()
	{
		input.onKey(KeyEvent.KEYCODE_F, true, false);
		assertEquals(-1, pad.axes[InputManagerConstants.ANALOG_LEFT_X], 0);
		input.onKey(KeyEvent.KEYCODE_H, true, false);
		assertEquals(0, pad.axes[InputManagerConstants.ANALOG_LEFT_X], 0);
		input.onKey(KeyEvent.KEYCODE_F, false, false);
		assertEquals(1, pad.axes[InputManagerConstants.ANALOG_LEFT_X], 0);
		input.onKey(KeyEvent.KEYCODE_H, false, false);
		assertEquals(0, pad.axes[InputManagerConstants.ANALOG_LEFT_X], 0);
	}

	@Test
	public void controllerHatAndTriggers()
	{
		input.onHat(-1, 1);
		assertTrue(pad.buttons[InputManagerConstants.BUTTON_LEFT]);
		assertTrue(pad.buttons[InputManagerConstants.BUTTON_DOWN]);
		input.onHat(0, 0);
		assertFalse(pad.buttons[InputManagerConstants.BUTTON_LEFT]);
		assertFalse(pad.buttons[InputManagerConstants.BUTTON_DOWN]);

		input.onTriggers(0.9f, 0);
		assertTrue(pad.buttons[InputManagerConstants.BUTTON_L2]);
		input.onTriggers(0, 0);
		assertFalse(pad.buttons[InputManagerConstants.BUTTON_L2]);

		//A trigger sent only as a key isn't released by the sticks' events
		input.onKey(KeyEvent.KEYCODE_BUTTON_R2, true, false);
		input.onTriggers(0, 0);
		assertTrue(pad.buttons[InputManagerConstants.BUTTON_R2]);
	}

	@Test
	public void everythingCanBeReleased()
	{
		input.onKey(KeyEvent.KEYCODE_ENTER, true, false);
		input.onSticks(1, 1, 1, 1);
		input.onHat(1, 0);
		input.releaseAll();
		for(int i = 0; i < InputManagerConstants.MAX; i++)
		{
			assertFalse(pad.buttons[i]);
			assertEquals(0, pad.axes[i], 0);
		}
		//Held through it: a new press is needed
		assertFalse(input.onKey(KeyEvent.KEYCODE_ENTER, false, false));
	}
}
