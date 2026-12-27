import { useLayoutEffect, useState } from "react";
import { ACTION_GROUPS, bindKey, canBindKey, defaultKeyBindings, keyLabel } from "../input/KeyBindings";
import { Preferences, TouchControls } from "../Preferences";

const TOUCH_CHOICES: { value: TouchControls, label: string }[] = [
  { value: "auto", label: "On touch screens" },
  { value: "on", label: "Always" },
  { value: "off", label: "Never" },
];

const SHORTCUTS = [
  { key: "F2", label: "Save in the current slot" },
  { key: "F4", label: "Load the current slot" },
  { key: "P", label: "Pause and resume" },
  { key: "M", label: "Sound on and off" },
];

type Props = {
  gamepads: string[],
  preferences: Preferences,
  onPreferences: (change: Partial<Preferences>) => void,
};

export function ControlsPanel({ gamepads, preferences, onPreferences }: Props) {
  // The action that waits for its key
  const [binding, setBinding] = useState("");
  const { keys } = preferences;

  // Listens by the time the page says to press a key
  useLayoutEffect(() => {
    if(!binding) {
      return;
    }
    // Before anything else sees the key
    const onKeyDown = (event: KeyboardEvent) => {
      event.preventDefault();
      event.stopPropagation();
      // The Enter that chose the button may still be held.
      if(event.repeat) {
        return;
      }
      if(event.code === "Escape") {
        setBinding("");
      } else if(canBindKey(event.code)) {
        onPreferences({ keys: bindKey(keys, binding, event.code) });
        setBinding("");
      }
    };
    window.addEventListener("keydown", onKeyDown, true);
    return () => window.removeEventListener("keydown", onKeyDown, true);
  }, [binding, keys, onPreferences]);

  return (
    <>
      <section className="settings-page">
        <h3>Controllers</h3>
        {gamepads.length !== 0 ? (
          <ul className="gamepads">{gamepads.map((name, index) => <li key={index}>{name}</li>)}</ul>
        ) : (
          <p className="panel-note">Connect a controller and press one of its buttons: it works at once.</p>
        )}
      </section>
      <section className="settings-page">
        <h3>On-screen buttons</h3>
        <label className="setting">
          <span className="setting-text"><span className="setting-label">Show them</span></span>
          <select
            aria-label="Show on-screen buttons"
            value={preferences.touchControls}
            onChange={(event) => onPreferences({ touchControls: event.target.value as TouchControls })}
          >
            {TOUCH_CHOICES.map(({ value, label }) => <option key={value} value={value}>{label}</option>)}
          </select>
        </label>
      </section>
      <section className="settings-page">
        <h3>Keyboard</h3>
        <p className="panel-note">Choose a button, then press its new key. The numpad's digits work like the others.</p>
        <div className="key-groups">
          {ACTION_GROUPS.map((group) => (
            <div className="key-group" key={group.title} role="group" aria-label={group.title}>
              <h4>{group.title}</h4>
              {group.actions.map(({ id, label }) => (
                <button
                  type="button"
                  className={binding === id ? "key-row key-row-waiting" : "key-row"}
                  key={id}
                  aria-label={binding === id ? `${label}: press a key` : `${label}: ${keyLabel(keys[id])}`}
                  onClick={() => setBinding(binding === id ? "" : id)}
                >
                  <span>{label}</span>
                  {binding === id ? <span className="key-wait">Press a key</span> : <kbd>{keyLabel(keys[id])}</kbd>}
                </button>
              ))}
            </div>
          ))}
        </div>
        <button type="button" className="button" onClick={() => onPreferences({ keys: defaultKeyBindings() })}>Back to the default keys</button>
      </section>
      <section className="settings-page">
        <h3>Shortcuts</h3>
        <p className="panel-note">A key that you give to the pad stops being a shortcut.</p>
        <ul className="shortcuts">
          {SHORTCUTS.map(({ key, label }) => <li key={key}><span>{label}</span><kbd>{key}</kbd></li>)}
        </ul>
      </section>
    </>
  );
}
