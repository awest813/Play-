// 24 by 24 outlines, drawn in the color of the text around them
const PATHS = {
  home: "M4 11l8-7 8 7M6 9.5V20h12V9.5",
  play: "M7 4.5v15l12-7.5z",
  pause: "M8 5v14M16 5v14",
  restart: "M4 4v5h5M4.6 9A8 8 0 1 1 4 13",
  save: "M5 4h11l3 3v13H5zM8 4v5h7V4M8 20v-6h8v6",
  load: "M12 4v11M7 11l5 5 5-5M4 20h16",
  saves: "M4 5h7v6H4zM13 5h7v6h-7zM4 13h7v6H4zM13 13h7v6h-7z",
  settings: "M4 7h9M17 7h3M4 17h3M11 17h9M15 5v4M9 15v4",
  controls: "M8 7h8a5 5 0 0 1 5 5l.6 4.2a2.2 2.2 0 0 1-4 1.4L16 15H8l-1.6 2.6a2.2 2.2 0 0 1-4-1.4L3 12a5 5 0 0 1 5-5zM8 9.5v3M6.5 11h3M15 11h.01M17.5 11h.01",
  volume: "M4 9.5v5h3.5L12 19V5L7.5 9.5zM15.5 9a4 4 0 0 1 0 6M18 6.5a8 8 0 0 1 0 11",
  muted: "M4 9.5v5h3.5L12 19V5L7.5 9.5zM16 9.5l5 5M21 9.5l-5 5",
  fullscreen: "M4 9V4h5M15 4h5v5M20 15v5h-5M9 20H4v-5",
  windowed: "M9 4v5H4M20 9h-5V4M15 20v-5h5M4 15h5v5",
  open: "M3 6h6l2 2.5h10V19H3z",
  close: "M6 6l12 12M18 6L6 18",
  disc: "M12 3a9 9 0 1 0 0 18 9 9 0 0 0 0-18zM12 9.5a2.5 2.5 0 1 0 0 5 2.5 2.5 0 0 0 0-5z",
};

export type IconName = keyof typeof PATHS;

export function Icon({ name }: { name: IconName }) {
  return (
    <svg className="icon" viewBox="0 0 24 24" aria-hidden="true" focusable="false">
      <path d={PATHS[name]} fill={name === "play" ? "currentColor" : "none"} />
    </svg>
  );
}

// The triangle of the app's icon (icons/MakeIcons.py)
export function Logo() {
  return (
    <svg className="logo" viewBox="-109 -104.5 218 209" aria-hidden="true" focusable="false">
      <path d="M0-104.5L109 104.5H-109zM0-24L-48.5 67H48.5z" fill="currentColor" fillRule="evenodd" />
    </svg>
  );
}
