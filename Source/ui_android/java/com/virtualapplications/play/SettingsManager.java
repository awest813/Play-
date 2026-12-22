package com.virtualapplications.play;

public class SettingsManager
{
	static
	{
		System.loadLibrary("Play");
	}

	public static native void save();

	//The emulator's settings, as JSON (see ui_shared/SettingsSchema.h)
	public static native String getSchema();

	//The closest value that a setting of the emulator can have
	public static native int getNearestValue(String name, int value);

	public static native void registerPreferenceBoolean(String name, boolean defaultValue);

	public static native boolean getPreferenceBoolean(String name);

	public static native void setPreferenceBoolean(String name, boolean value);

	public static native int getPreferenceInteger(String name);

	public static native void setPreferenceInteger(String name, int value);
}
