import { useState } from "react";
import { PlayModule } from "../PlayModule";
import { Preferences } from "../Preferences";

type Setting = {
  key: string,
  type: "boolean" | "integer",
  label: string,
  help: string,
  value: number,
  default: number,
  choices?: { value: number, label: string }[],
  minimum?: number,
  maximum?: number,
  step?: number,
};

type SettingsPage = {
  id: string,
  label: string,
  settings: Setting[],
};

// Settings for things the web version doesn't have, or that the page decides
const HIDDEN = [
  "ps2.bios.mode",
  "ps2.bios.skipmenu",
  "renderer.presentationmode",
  "renderer.vulkan.basicfeatures",
  "renderer.pipelinecache",
];
const PAGE_ORDER = ["video", "general", "audio", "emulation"];

function readSettings(): SettingsPage[] {
  const pages: SettingsPage[] = JSON.parse(PlayModule.getSettings());
  return pages
    .filter(({ id }) => PAGE_ORDER.indexOf(id) !== -1)
    .map((page) => ({ ...page, settings: page.settings.filter(({ key }) => HIDDEN.indexOf(key) === -1) }))
    .filter(({ settings }) => settings.length !== 0)
    .sort((a, b) => PAGE_ORDER.indexOf(a.id) - PAGE_ORDER.indexOf(b.id));
}

type SwitchProps = {
  label: string,
  help?: string,
  checked: boolean,
  onChange: (checked: boolean) => void,
};

export function Switch({ label, help, checked, onChange }: SwitchProps) {
  return (
    <label className="setting setting-switch">
      <span className="setting-text">
        <span className="setting-label">{label}</span>
        {help ? <span className="setting-help">{help}</span> : null}
      </span>
      <input type="checkbox" className="switch" checked={checked} aria-label={label} onChange={(event) => onChange(event.target.checked)} />
    </label>
  );
}

function SettingRow({ setting, onChange }: { setting: Setting, onChange: (value: number) => void }) {
  if(setting.type === "boolean") {
    return <Switch label={setting.label} help={setting.help} checked={setting.value !== 0} onChange={(checked) => onChange(checked ? 1 : 0)} />;
  }
  return (
    <label className="setting">
      <span className="setting-text">
        <span className="setting-label">
          {setting.label}
          {setting.choices ? null : <output>{setting.value}</output>}
        </span>
        {setting.help ? <span className="setting-help">{setting.help}</span> : null}
      </span>
      {setting.choices ? (
        <select value={setting.value} aria-label={setting.label} onChange={(event) => onChange(Number(event.target.value))}>
          {setting.choices.map(({ value, label }) => <option key={value} value={value}>{label}</option>)}
        </select>
      ) : (
        <input
          type="range"
          aria-label={setting.label}
          min={setting.minimum}
          max={setting.maximum}
          step={setting.step}
          value={setting.value}
          onChange={(event) => onChange(Number(event.target.value))}
        />
      )}
    </label>
  );
}

type Props = {
  preferences: Preferences,
  onPreferences: (change: Partial<Preferences>) => void,
};

export function SettingsPanel({ preferences, onPreferences }: Props) {
  const [pages, setPages] = useState(readSettings);
  const change = (key: string, value: number) => {
    PlayModule.setSetting(key, value);
    setPages((previous) => previous.map((page) => (
      { ...page, settings: page.settings.map((setting) => setting.key === key ? { ...setting, value } : setting) }
    )));
  };
  const changed: Setting[] = [];
  pages.forEach(({ settings }) => settings.forEach((setting) => {
    if(setting.value !== setting.default) {
      changed.push(setting);
    }
  }));
  return (
    <>
      {pages.map((page) => (
        <section className="settings-page" key={page.id}>
          <h3>{page.label}</h3>
          {page.settings.map((setting) => (
            <SettingRow key={setting.key} setting={setting} onChange={(value) => change(setting.key, value)} />
          ))}
        </section>
      ))}
      <section className="settings-page">
        <h3>This page</h3>
        <Switch
          label="Pause when the page is hidden"
          help="When you switch to another tab, or minimize the browser."
          checked={preferences.pauseWhenHidden}
          onChange={(pauseWhenHidden) => onPreferences({ pauseWhenHidden })}
        />
      </section>
      <button type="button" className="button" disabled={changed.length === 0} onClick={() => changed.forEach((setting) => change(setting.key, setting.default))}>
        Back to the defaults
      </button>
    </>
  );
}
