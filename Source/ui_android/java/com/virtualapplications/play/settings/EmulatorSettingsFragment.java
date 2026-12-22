package com.virtualapplications.play.settings;

import android.content.Context;
import android.os.Bundle;
import android.text.InputType;

import com.virtualapplications.play.R;
import com.virtualapplications.play.SettingsManager;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.util.HashMap;
import java.util.Map;

import androidx.preference.EditTextPreference;
import androidx.preference.ListPreference;
import androidx.preference.Preference;
import androidx.preference.PreferenceCategory;
import androidx.preference.PreferenceFragmentCompat;
import androidx.preference.SeekBarPreference;
import androidx.preference.SwitchPreferenceCompat;

/**
 * The app's own settings (R.xml.preferences_emu), and the emulator's, which
 * come from its settings registry: a new setting there shows up here.
 */
public class EmulatorSettingsFragment extends PreferenceFragmentCompat
{
	//A wider range is typed in: a slider couldn't pick a value
	private static final int MAX_SLIDER_RANGE = 1000;

	//Settings whose texts are translated. Others show the registry's, in English.
	private static final Map<String, int[]> TRANSLATIONS = new HashMap<>();
	static
	{
		TRANSLATIONS.put("ps2.limitframerate", new int[] {
				R.string.pref_emu_general_limit_frame_rate_title, R.string.pref_emu_general_limit_frame_rate_summary});
		TRANSLATIONS.put("renderer.opengl.resfactor", new int[] {R.string.pref_emu_video_res_factor_title, 0});
		TRANSLATIONS.put("renderer.widescreen", new int[] {
				R.string.pref_emu_video_widescreen_title, R.string.pref_emu_video_widescreen_summary});
		TRANSLATIONS.put("renderer.opengl.forcebilineartextures", new int[] {
				R.string.pref_emu_video_force_bilinear_title, R.string.pref_emu_video_force_bilinear_summary});
		TRANSLATIONS.put("renderer.presentationmode", new int[] {R.string.pref_emu_video_presentation_mode_title, 0});
		TRANSLATIONS.put("audio.spublockcount", new int[] {R.string.pref_emu_audio_spublockcount_title, 0});
	}

	@Override
	public void onCreatePreferences(Bundle savedInstanceState, String rootKey)
	{
		getPreferenceManager().setPreferenceDataStore(new EmulatorDataStore());
		addPreferencesFromResource(R.xml.preferences_emu);
		try
		{
			final JSONArray pages = new JSONArray(SettingsManager.getSchema());
			for(int i = 0; i < pages.length(); i++)
			{
				addPage(pages.getJSONObject(i));
			}
		}
		catch(JSONException e)
		{
			throw new IllegalStateException("Bad settings schema.", e);
		}
	}

	@Override
	public void onStop()
	{
		super.onStop();
		SettingsManager.save();
	}

	private void addPage(final JSONObject page) throws JSONException
	{
		final String key = "page." + page.getString("id");
		PreferenceCategory category = findPreference(key);
		if(category == null)
		{
			category = new PreferenceCategory(requireContext());
			category.setKey(key);
			category.setTitle(page.getString("label"));
			category.setIconSpaceReserved(false);
			getPreferenceScreen().addPreference(category);
		}
		final JSONArray settings = page.getJSONArray("settings");
		for(int i = 0; i < settings.length(); i++)
		{
			category.addPreference(createPreference(requireContext(), settings.getJSONObject(i)));
		}
	}

	private static Preference createPreference(final Context context, final JSONObject setting) throws JSONException
	{
		final String key = setting.getString("key");
		String title = setting.getString("label");
		String help = setting.getString("help");
		final int[] translation = TRANSLATIONS.get(key);
		if(translation != null)
		{
			title = context.getString(translation[0]);
			if(translation[1] != 0) help = context.getString(translation[1]);
		}

		final Preference preference;
		if(setting.getString("type").equals("boolean"))
		{
			preference = new SwitchPreferenceCompat(context);
			preference.setSummary(help);
		}
		else if(setting.has("choices"))
		{
			preference = createList(context, key, setting.getJSONArray("choices"));
		}
		else if((setting.getInt("maximum") - setting.getInt("minimum")) <= MAX_SLIDER_RANGE)
		{
			preference = createSlider(context, setting);
			preference.setSummary(help);
		}
		else
		{
			preference = createNumberField(context);
			((EditTextPreference)preference).setDialogTitle(title);
		}
		preference.setKey(key);
		preference.setTitle(title);
		preference.setIconSpaceReserved(false);
		return preference;
	}

	private static Preference createList(final Context context, final String key, final JSONArray choices) throws JSONException
	{
		final ListPreference list = new ListPreference(context);
		CharSequence[] labels = new CharSequence[choices.length()];
		final CharSequence[] values = new CharSequence[choices.length()];
		for(int i = 0; i < choices.length(); i++)
		{
			labels[i] = choices.getJSONObject(i).getString("label");
			values[i] = String.valueOf(choices.getJSONObject(i).getInt("value"));
		}
		if(key.equals("renderer.presentationmode"))
		{
			final CharSequence[] translated = context.getResources().getTextArray(R.array.pref_emu_video_presentation_mode_entries);
			if(translated.length == labels.length) labels = translated;
		}
		list.setEntries(labels);
		list.setEntryValues(values);
		list.setPositiveButtonText(null);
		list.setNegativeButtonText(null);
		list.setSummaryProvider(ListPreference.SimpleSummaryProvider.getInstance());
		return list;
	}

	private static Preference createSlider(final Context context, final JSONObject setting) throws JSONException
	{
		final SeekBarPreference slider = new SeekBarPreference(context);
		slider.setMax(setting.getInt("maximum"));
		slider.setMin(setting.getInt("minimum"));
		slider.setSeekBarIncrement(setting.getInt("step"));
		slider.setShowSeekBarValue(true);
		//Sliders move by one: go to the nearest step
		slider.setOnPreferenceChangeListener((preference, value) -> {
			final int nearest = SettingsManager.getNearestValue(preference.getKey(), (Integer)value);
			if(nearest == (Integer)value) return true;
			slider.setValue(nearest);
			return false;
		});
		return slider;
	}

	private static Preference createNumberField(final Context context)
	{
		final EditTextPreference field = new EditTextPreference(context);
		field.setOnBindEditTextListener(editText -> {
			editText.setInputType(InputType.TYPE_CLASS_NUMBER);
			editText.setSelection(editText.getText().length());
		});
		//Show the value that was kept, which can be another than the one typed
		field.setOnPreferenceChangeListener((preference, value) -> {
			try
			{
				final int nearest = SettingsManager.getNearestValue(preference.getKey(), Integer.parseInt((String)value));
				field.setText(String.valueOf(nearest));
			}
			catch(NumberFormatException e)
			{
				//Not a number: the value stays as it was
			}
			return false;
		});
		field.setSummaryProvider(EditTextPreference.SimpleSummaryProvider.getInstance());
		return field;
	}
}
