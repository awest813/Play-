package com.virtualapplications.play;

import android.app.*;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.os.*;

import androidx.drawerlayout.widget.DrawerLayout;

import android.util.*;
import android.view.*;
import android.widget.*;
import android.widget.Toast;

import static com.virtualapplications.play.Constants.PREF_EMU_GENERAL_SHOWFPS;
import static com.virtualapplications.play.Constants.PREF_EMU_GENERAL_SHOWVIRTUALPAD;

public class EmulatorActivity extends Activity
{
	private static final int _settingsIntentRequestCode = 0xBEEF;
	private final Handler _statsTimerHandler = new Handler();
	private Runnable _statsTimerRunnable;
	private TextView _fpsTextView;
	private TextView _profileTextView;
	private boolean _surfaceCreated = false;
	private boolean _activityRunning = false;
	//While a keyboard or a controller is used, until the screen is touched
	private boolean _virtualPadHidden = false;
	private final HardwareInput _hardwareInput = new HardwareInput(new HardwareInput.Output()
	{
		@Override
		public void setButtonState(int button, boolean pressed)
		{
			InputManager.setButtonState(button, pressed);
		}

		@Override
		public void setAxisState(int axis, float value)
		{
			InputManager.setAxisState(axis, value);
		}
	});
	protected EmulatorDrawerFragment _drawerFragment;

	public static void RegisterPreferences(Context context)
	{
		SettingsManager.registerPreferenceBoolean(PREF_EMU_GENERAL_SHOWFPS, false);
		SettingsManager.registerPreferenceBoolean(PREF_EMU_GENERAL_SHOWVIRTUALPAD,
				context.getPackageManager().hasSystemFeature(PackageManager.FEATURE_TOUCHSCREEN));
	}

	@Override
	protected void onCreate(Bundle savedInstanceState)
	{
		super.onCreate(savedInstanceState);
		//Log.w(Constants.TAG, "EmulatorActivity - onCreate");

		ThemeManager.applyTheme(this, null);
		setContentView(R.layout.emulator);
		setupWindow();

		_drawerFragment = (EmulatorDrawerFragment)getFragmentManager().findFragmentById(R.id.emulator_drawer);
		_drawerFragment.setEventListener(
				new EmulatorDrawerFragment.EventListener()
				{
					@Override
					public void onExitSelected()
					{
						finish();
					}

					@Override
					public void onSaveStateSelected()
					{
						int messageStringId = R.string.emulator_save_state_ok;
						try
						{
							NativeInterop.saveState(0);
						}
						catch(Exception e)
						{
							messageStringId = R.string.emulator_save_state_fail;
						}
						Toast toast = Toast.makeText(
								getApplicationContext(), getString(messageStringId), Toast.LENGTH_SHORT
						);
						toast.show();
						_drawerFragment.closeDrawer();
					}

					@Override
					public void onLoadStateSelected()
					{
						int messageStringId = R.string.emulator_load_state_ok;
						try
						{
							NativeInterop.loadState(0);
						}
						catch(Exception e)
						{
							messageStringId = R.string.emulator_load_state_fail;
						}
						Toast toast = Toast.makeText(
								getApplicationContext(), getString(messageStringId), Toast.LENGTH_SHORT
						);
						toast.show();
						_drawerFragment.closeDrawer();
					}

					@Override
					public void onSettingsSelected()
					{
						Intent intent = new Intent(getApplicationContext(), SettingsActivity.class);
						startActivityForResult(intent, _settingsIntentRequestCode);
					}
				}
		);

		View fragmentView = findViewById(R.id.emulator_drawer);
		DrawerLayout drawerLayout = findViewById(R.id.emulator_drawer_layout);
		_drawerFragment.setUp(fragmentView, drawerLayout);

		_fpsTextView = findViewById(R.id.emulator_fps);
		_profileTextView = findViewById(R.id.emulator_profile);

		_statsTimerRunnable =
				() -> {
					int frames = StatsManager.getFrames();
					int drawCalls = StatsManager.getDrawCalls();
					int dcpf = frames != 0 ? drawCalls / frames : 0;
					_fpsTextView.setText(String.format("%d f/s, %d dc/f", frames, dcpf));
					if(StatsManager.isProfiling())
					{
						String profilingInfo = StatsManager.getProfilingInfo();
						_profileTextView.setText(profilingInfo);
					}
					StatsManager.clearStats();
					_statsTimerHandler.postDelayed(_statsTimerRunnable, 1000);
				};
	}

	@Override
	protected void onPostCreate(Bundle savedInstanceState)
	{
		super.onPostCreate(savedInstanceState);

		SurfaceView renderView = findViewById(R.id.emulator_view);
		SurfaceHolder holder = renderView.getHolder();
		holder.addCallback(new SurfaceCallback());

		updateOnScreenWidgets();
	}

	@Override
	public void onAttachedToWindow()
	{
		super.onAttachedToWindow();
		if(Build.VERSION.SDK_INT >= Build.VERSION_CODES.P)
		{
			DisplayCutout displayCutout = getWindow().getDecorView().getRootWindowInsets().getDisplayCutout();
			if(displayCutout != null)
			{
				_fpsTextView.setX(displayCutout.getSafeInsetLeft());
			}
		}
	}

	@Override
	protected void onActivityResult(int requestCode, int resultCode, Intent data)
	{
		if(requestCode == _settingsIntentRequestCode)
		{
			updateOnScreenWidgets();
			NativeInterop.notifyPreferencesChanged();
		}
		super.onActivityResult(requestCode, resultCode, data);
	}

	@Override
	public void onWindowFocusChanged(boolean hasFocus)
	{
		super.onWindowFocusChanged(hasFocus);
		if(hasFocus)
		{
			setupWindow();
		}
		else
		{
			_hardwareInput.releaseAll();
		}
	}

	@Override
	public void onPause()
	{
		super.onPause();
		_activityRunning = false;
		updateVirtualMachineState();
	}

	@Override
	public void onResume()
	{
		super.onResume();
		_activityRunning = true;
		updateVirtualMachineState();
	}

	@Override
	public void onDestroy()
	{
		stopStatsTimer();
		super.onDestroy();
	}

	@Override
	public boolean dispatchKeyEvent(KeyEvent event)
	{
		if(_drawerFragment.isDrawerOpened())
		{
			return super.dispatchKeyEvent(event);
		}
		int action = event.getAction();
		if(action == KeyEvent.ACTION_DOWN || action == KeyEvent.ACTION_UP)
		{
			boolean pressed = action == KeyEvent.ACTION_DOWN;
			if(event.getKeyCode() == KeyEvent.KEYCODE_ESCAPE)
			{
				//Opens the menu, like the back button
				if(!pressed) onBackPressed();
				return true;
			}
			boolean hasModifier = event.isCtrlPressed() || event.isAltPressed() || event.isMetaPressed();
			if(_hardwareInput.onKey(event.getKeyCode(), pressed, hasModifier))
			{
				if(pressed) setVirtualPadHidden(true);
				return true;
			}
		}
		//Log.w(Constants.TAG, String.format("Key event %d, device id %d.", event.getKeyCode(), event.getDeviceId()));
		return super.dispatchKeyEvent(event);
	}

	@Override
	public boolean dispatchGenericMotionEvent(MotionEvent event)
	{
		if(!_drawerFragment.isDrawerOpened() &&
				event.isFromSource(InputDevice.SOURCE_JOYSTICK) &&
				event.getActionMasked() == MotionEvent.ACTION_MOVE)
		{
			_hardwareInput.onSticks(
					event.getAxisValue(MotionEvent.AXIS_X), event.getAxisValue(MotionEvent.AXIS_Y),
					event.getAxisValue(MotionEvent.AXIS_Z), event.getAxisValue(MotionEvent.AXIS_RZ));
			_hardwareInput.onHat(event.getAxisValue(MotionEvent.AXIS_HAT_X), event.getAxisValue(MotionEvent.AXIS_HAT_Y));
			_hardwareInput.onTriggers(
					Math.max(event.getAxisValue(MotionEvent.AXIS_LTRIGGER), event.getAxisValue(MotionEvent.AXIS_BRAKE)),
					Math.max(event.getAxisValue(MotionEvent.AXIS_RTRIGGER), event.getAxisValue(MotionEvent.AXIS_GAS)));
			//Handled: otherwise, Android presses the directional pad with the left stick
			return true;
		}
		return super.dispatchGenericMotionEvent(event);
	}

	@Override
	public boolean dispatchTouchEvent(MotionEvent event)
	{
		if(event.getActionMasked() == MotionEvent.ACTION_DOWN && event.getToolType(0) == MotionEvent.TOOL_TYPE_FINGER)
		{
			setVirtualPadHidden(false);
		}
		return super.dispatchTouchEvent(event);
	}

	@Override
	public void onBackPressed()
	{
		if(_drawerFragment.isDrawerOpened())
		{
			_drawerFragment.closeDrawer();
		}
		else
		{
			_hardwareInput.releaseAll();
			_drawerFragment.openDrawer();
		}
	}

	private void startStatsTimer()
	{
		_statsTimerHandler.postDelayed(_statsTimerRunnable, 1000);
	}

	private void stopStatsTimer()
	{
		_statsTimerHandler.removeCallbacks(_statsTimerRunnable);
	}

	private void setupWindow()
	{
		getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
		getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_LAYOUT_STABLE |
				View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION |
				View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN |
				View.SYSTEM_UI_FLAG_HIDE_NAVIGATION |
				View.SYSTEM_UI_FLAG_FULLSCREEN |
				View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY);
	}

	private void updateVirtualMachineState()
	{
		//State must not be touched if surface wasn't created
		if(!_surfaceCreated) return;
		if(_activityRunning)
		{
			NativeInterop.resumeVirtualMachine();
		}
		else
		{
			NativeInterop.pauseVirtualMachine();
		}
	}

	private void setVirtualPadHidden(boolean hidden)
	{
		if(_virtualPadHidden == hidden) return;
		_virtualPadHidden = hidden;
		updateVirtualPad();
	}

	private void updateVirtualPad()
	{
		boolean enabled = SettingsManager.getPreferenceBoolean(PREF_EMU_GENERAL_SHOWVIRTUALPAD);
		//Invisible rather than gone keeps its layout: the touch that shows it counts
		int visibility = !enabled ? View.GONE : (_virtualPadHidden ? View.INVISIBLE : View.VISIBLE);
		findViewById(R.id.emulator_virtualpad).setVisibility(visibility);
	}

	private void updateOnScreenWidgets()
	{
		updateVirtualPad();

		boolean fpsVisible = SettingsManager.getPreferenceBoolean(PREF_EMU_GENERAL_SHOWFPS) || StatsManager.isProfiling();

		_fpsTextView.setVisibility(fpsVisible ? View.VISIBLE : View.GONE);
		_profileTextView.setVisibility(fpsVisible ? View.VISIBLE : View.GONE);

		stopStatsTimer();
		if(fpsVisible)
		{
			startStatsTimer();
		}
	}

	private class SurfaceCallback implements SurfaceHolder.Callback
	{
		@Override
		public void surfaceChanged(SurfaceHolder holder, int format, int width, int height)
		{
			//Log.w(Constants.TAG, String.format("surfaceChanged -> format: %d, width: %d, height: %d", format, width, height));
			Surface surface = holder.getSurface();
			NativeInterop.setupGsHandler(surface);
			_surfaceCreated = true;
			updateVirtualMachineState();
		}

		@Override
		public void surfaceCreated(SurfaceHolder holder)
		{
			Log.w(Constants.TAG, "surfaceCreated");
		}

		@Override
		public void surfaceDestroyed(SurfaceHolder holder)
		{
			Log.w(Constants.TAG, "surfaceDestroyed");
			//A window can lose its surface without being paused (on a Chromebook,
			//for example). The game goes on with the next one.
			if(_surfaceCreated)
			{
				NativeInterop.pauseVirtualMachine();
				_surfaceCreated = false;
			}
		}
	}
}
