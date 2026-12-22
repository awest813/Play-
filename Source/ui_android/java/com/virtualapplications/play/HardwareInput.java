package com.virtualapplications.play;

import android.view.KeyEvent;

import java.util.HashSet;
import java.util.Set;

//Turns a keyboard's and a game controller's events into the pad's state. The
//keys are the desktop and web versions' defaults.
class HardwareInput
{
	public interface Output
	{
		void setButtonState(int button, boolean pressed);

		void setAxisState(int axis, float value);
	}

	private static final int NONE = -1;
	private static final float TRIGGER_THRESHOLD = 0.5f;
	private static final float HAT_THRESHOLD = 0.5f;

	//Axis, key towards -1, key towards 1
	private static final int[][] AXIS_KEYS =
			{
					{InputManagerConstants.ANALOG_LEFT_X, KeyEvent.KEYCODE_F, KeyEvent.KEYCODE_H},
					{InputManagerConstants.ANALOG_LEFT_Y, KeyEvent.KEYCODE_T, KeyEvent.KEYCODE_G},
					{InputManagerConstants.ANALOG_RIGHT_X, KeyEvent.KEYCODE_J, KeyEvent.KEYCODE_L},
					{InputManagerConstants.ANALOG_RIGHT_Y, KeyEvent.KEYCODE_I, KeyEvent.KEYCODE_K},
			};

	private final Output _output;
	private final Set<Integer> _pressedKeys = new HashSet<>();
	//Buttons held through a motion event: a hat's directions and the triggers
	private final Set<Integer> _motionButtons = new HashSet<>();

	public HardwareInput(Output output)
	{
		_output = output;
	}

	//Returns whether the pad uses the key. Keys pressed with Ctrl, Alt or the
	//like are shortcuts, left to the system.
	public boolean onKey(int keyCode, boolean pressed, boolean hasModifier)
	{
		int button = getButton(keyCode);
		int[] axisKeys = getAxisKeys(keyCode);
		if(button == NONE && axisKeys == null) return false;
		//A key released is always followed, or it would stay pressed
		if(pressed ? hasModifier : !_pressedKeys.contains(keyCode)) return false;
		if(pressed)
		{
			_pressedKeys.add(keyCode);
		}
		else
		{
			_pressedKeys.remove(keyCode);
		}
		if(button != NONE)
		{
			_output.setButtonState(button, pressed);
		}
		else
		{
			float value = 0;
			if(_pressedKeys.contains(axisKeys[1])) value -= 1;
			if(_pressedKeys.contains(axisKeys[2])) value += 1;
			_output.setAxisState(axisKeys[0], value);
		}
		return true;
	}

	public void onSticks(float leftX, float leftY, float rightX, float rightY)
	{
		_output.setAxisState(InputManagerConstants.ANALOG_LEFT_X, leftX);
		_output.setAxisState(InputManagerConstants.ANALOG_LEFT_Y, leftY);
		_output.setAxisState(InputManagerConstants.ANALOG_RIGHT_X, rightX);
		_output.setAxisState(InputManagerConstants.ANALOG_RIGHT_Y, rightY);
	}

	public void onHat(float x, float y)
	{
		setMotionButton(InputManagerConstants.BUTTON_LEFT, x < -HAT_THRESHOLD);
		setMotionButton(InputManagerConstants.BUTTON_RIGHT, x > HAT_THRESHOLD);
		setMotionButton(InputManagerConstants.BUTTON_UP, y < -HAT_THRESHOLD);
		setMotionButton(InputManagerConstants.BUTTON_DOWN, y > HAT_THRESHOLD);
	}

	public void onTriggers(float left, float right)
	{
		setMotionButton(InputManagerConstants.BUTTON_L2, left > TRIGGER_THRESHOLD);
		setMotionButton(InputManagerConstants.BUTTON_R2, right > TRIGGER_THRESHOLD);
	}

	//For when the events go elsewhere: the ones that release won't come
	public void releaseAll()
	{
		_pressedKeys.clear();
		_motionButtons.clear();
		for(int i = 0; i < InputManagerConstants.MAX; i++)
		{
			if(i <= InputManagerConstants.ANALOG_RIGHT_Y)
			{
				_output.setAxisState(i, 0);
			}
			else
			{
				_output.setButtonState(i, false);
			}
		}
	}

	//Some controllers send these as keys too, so only changes count
	private void setMotionButton(int button, boolean pressed)
	{
		boolean changed = pressed ? _motionButtons.add(button) : _motionButtons.remove(button);
		if(changed)
		{
			_output.setButtonState(button, pressed);
		}
	}

	private static int[] getAxisKeys(int keyCode)
	{
		for(int[] axisKeys : AXIS_KEYS)
		{
			if(keyCode == axisKeys[1] || keyCode == axisKeys[2]) return axisKeys;
		}
		return null;
	}

	private static int getButton(int keyCode)
	{
		switch(keyCode)
		{
		case KeyEvent.KEYCODE_DPAD_UP:
			return InputManagerConstants.BUTTON_UP;
		case KeyEvent.KEYCODE_DPAD_DOWN:
			return InputManagerConstants.BUTTON_DOWN;
		case KeyEvent.KEYCODE_DPAD_LEFT:
			return InputManagerConstants.BUTTON_LEFT;
		case KeyEvent.KEYCODE_DPAD_RIGHT:
			return InputManagerConstants.BUTTON_RIGHT;
		case KeyEvent.KEYCODE_BUTTON_A:
		case KeyEvent.KEYCODE_Z:
			return InputManagerConstants.BUTTON_CROSS;
		case KeyEvent.KEYCODE_BUTTON_B:
		case KeyEvent.KEYCODE_X:
			return InputManagerConstants.BUTTON_CIRCLE;
		case KeyEvent.KEYCODE_BUTTON_X:
		case KeyEvent.KEYCODE_A:
			return InputManagerConstants.BUTTON_SQUARE;
		case KeyEvent.KEYCODE_BUTTON_Y:
		case KeyEvent.KEYCODE_S:
			return InputManagerConstants.BUTTON_TRIANGLE;
		case KeyEvent.KEYCODE_BUTTON_L1:
		case KeyEvent.KEYCODE_1:
			return InputManagerConstants.BUTTON_L1;
		case KeyEvent.KEYCODE_BUTTON_L2:
		case KeyEvent.KEYCODE_2:
			return InputManagerConstants.BUTTON_L2;
		case KeyEvent.KEYCODE_BUTTON_THUMBL:
		case KeyEvent.KEYCODE_3:
			return InputManagerConstants.BUTTON_L3;
		case KeyEvent.KEYCODE_BUTTON_R1:
		case KeyEvent.KEYCODE_8:
			return InputManagerConstants.BUTTON_R1;
		case KeyEvent.KEYCODE_BUTTON_R2:
		case KeyEvent.KEYCODE_9:
			return InputManagerConstants.BUTTON_R2;
		case KeyEvent.KEYCODE_BUTTON_THUMBR:
		case KeyEvent.KEYCODE_0:
			return InputManagerConstants.BUTTON_R3;
		case KeyEvent.KEYCODE_BUTTON_START:
		case KeyEvent.KEYCODE_ENTER:
			return InputManagerConstants.BUTTON_START;
		case KeyEvent.KEYCODE_BUTTON_SELECT:
		case KeyEvent.KEYCODE_DEL: //Backspace
			return InputManagerConstants.BUTTON_SELECT;
		default:
			return NONE;
		}
	}
}
