import { PointerEvent, useEffect, useRef, useState } from "react";
import { PadButton, PadInput } from "../input/PadInput";

type ButtonProps = {
  pad: PadInput,
  button: PadButton,
  name: string,
  label?: string,
  className?: string,
};

function TouchButton({ pad, button, name, label, className }: ButtonProps) {
  const [pressed, setPressed] = useState(false);
  const set = (value: boolean) => {
    setPressed(value);
    pad.set("touch", button, value ? 1 : 0);
  };
  return (
    <button
      type="button"
      tabIndex={-1}
      aria-label={name}
      className={`touch-button ${className || ""} ${pressed ? "touch-pressed" : ""}`}
      onPointerDown={(event) => {
        event.preventDefault();
        event.currentTarget.setPointerCapture(event.pointerId);
        set(true);
      }}
      onPointerUp={() => set(false)}
      onPointerCancel={() => set(false)}
      onLostPointerCapture={() => set(false)}
      onContextMenu={(event) => event.preventDefault()}
    >
      {label || name}
    </button>
  );
}

// Where a finger is on a round control, from -1 to 1 each way
function position(event: PointerEvent<HTMLElement>): [number, number] {
  const box = event.currentTarget.getBoundingClientRect();
  const x = (event.clientX - box.left) / box.width * 2 - 1;
  const y = (event.clientY - box.top) / box.height * 2 - 1;
  const length = Math.max(1, Math.sqrt(x * x + y * y));
  return [x / length, y / length];
}

type ZoneProps = {
  name: string,
  className: string,
  onMove: (x: number, y: number) => void,
};

function TouchZone({ name, className, onMove }: ZoneProps) {
  const pointer = useRef(-1);
  const [[x, y], setPosition] = useState<[number, number]>([0, 0]);
  const move = (next: [number, number]) => {
    setPosition(next);
    onMove(next[0], next[1]);
  };
  const end = (event: PointerEvent<HTMLElement>) => {
    if(event.pointerId === pointer.current) {
      pointer.current = -1;
      move([0, 0]);
    }
  };
  return (
    <div
      role="img"
      aria-label={name}
      className={className}
      onPointerDown={(event) => {
        event.preventDefault();
        if(pointer.current === -1) {
          pointer.current = event.pointerId;
          event.currentTarget.setPointerCapture(event.pointerId);
          move(position(event));
        }
      }}
      onPointerMove={(event) => {
        if(event.pointerId === pointer.current) {
          move(position(event));
        }
      }}
      onPointerUp={end}
      onPointerCancel={end}
      onLostPointerCapture={end}
      onContextMenu={(event) => event.preventDefault()}
    >
      <span className="touch-knob" style={{ transform: `translate(${x * 50}%, ${y * 50}%)` }} />
    </div>
  );
}

// How far a finger has to be on one axis of the d-pad to press it: diagonals
// press two
const DPAD_THRESHOLD = 0.38;

export function TouchPad({ pad }: { pad: PadInput }) {
  // They can go away under a finger, when a controller is connected.
  useEffect(() => () => pad.release("touch"), [pad]);
  const moveDpad = (x: number, y: number) => {
    pad.set("touch", PadButton.Left, x < -DPAD_THRESHOLD ? 1 : 0);
    pad.set("touch", PadButton.Right, x > DPAD_THRESHOLD ? 1 : 0);
    pad.set("touch", PadButton.Up, y < -DPAD_THRESHOLD ? 1 : 0);
    pad.set("touch", PadButton.Down, y > DPAD_THRESHOLD ? 1 : 0);
  };
  const moveStick = (axisX: PadButton, axisY: PadButton) => (x: number, y: number) => {
    pad.set("touch", axisX, x);
    pad.set("touch", axisY, y);
  };
  return (
    <div className="touch-pad" role="group" aria-label="On-screen buttons">
      <div className="touch-side touch-left">
        <div className="touch-shoulders">
          <TouchButton pad={pad} button={PadButton.L2} name="L2" />
          <TouchButton pad={pad} button={PadButton.L1} name="L1" />
        </div>
        <TouchZone name="D-pad" className="touch-dpad" onMove={moveDpad} />
        <TouchZone name="Left stick" className="touch-stick" onMove={moveStick(PadButton.LeftX, PadButton.LeftY)} />
      </div>
      <div className="touch-middle">
        <TouchButton pad={pad} button={PadButton.L3} name="L3" />
        <TouchButton pad={pad} button={PadButton.Select} name="Select" />
        <TouchButton pad={pad} button={PadButton.Start} name="Start" />
        <TouchButton pad={pad} button={PadButton.R3} name="R3" />
      </div>
      <div className="touch-side touch-right">
        <div className="touch-shoulders">
          <TouchButton pad={pad} button={PadButton.R1} name="R1" />
          <TouchButton pad={pad} button={PadButton.R2} name="R2" />
        </div>
        <div className="touch-face">
          <TouchButton pad={pad} button={PadButton.Triangle} name="Triangle" label="△" className="touch-triangle" />
          <TouchButton pad={pad} button={PadButton.Square} name="Square" label="□" className="touch-square" />
          <TouchButton pad={pad} button={PadButton.Circle} name="Circle" label="○" className="touch-circle" />
          <TouchButton pad={pad} button={PadButton.Cross} name="Cross" label="✕" className="touch-cross" />
        </div>
        <TouchZone name="Right stick" className="touch-stick" onMove={moveStick(PadButton.RightX, PadButton.RightY)} />
      </div>
    </div>
  );
}
