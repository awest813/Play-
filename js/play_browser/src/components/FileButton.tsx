import { ChangeEvent, ReactNode, useRef } from "react";

type Props = {
  label: string,
  accept: string,
  className?: string,
  disabled?: boolean,
  // Another way to choose a file, if the browser has one
  pick?: () => void,
  onFile: (file: File) => void,
  children: ReactNode,
};

// A button that asks for a file. The input stays in the page for the browsers
// (and the tests) that need it, but only the button can be seen or reached.
export function FileButton({ label, accept, className, disabled, pick, onFile, children }: Props) {
  const input = useRef<HTMLInputElement>(null);

  const handleChange = (event: ChangeEvent<HTMLInputElement>) => {
    const { files } = event.target;
    const file = files && files.length !== 0 ? files[0] : null;
    // A second pick of the same path does not fire change unless the value is cleared.
    event.target.value = "";
    if(file) {
      onFile(file);
    }
  };

  return (
    <>
      <button
        type="button"
        className={className || "button"}
        disabled={disabled}
        onClick={() => pick ? pick() : input.current?.click()}
      >
        {children}
      </button>
      <input
        ref={input}
        className="visually-hidden"
        type="file"
        tabIndex={-1}
        aria-label={label}
        accept={accept}
        onChange={handleChange}
        disabled={disabled}
      />
    </>
  );
}
