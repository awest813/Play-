import { KeyboardEvent, useEffect, useRef } from "react";

export type QuestionText = {
  title: string,
  text: string,
  // What the button that goes on says
  action: string,
  // What the other one says, if not "Keep playing"
  cancel?: string,
};

type Props = QuestionText & {
  onAnswer: (goOn: boolean) => void,
};

// The browser's own question would leave full screen, and stop the page's
// thread while the game goes on.
export function Question({ title, text, action, cancel: cancelText, onAnswer }: Props) {
  const cancel = useRef<HTMLButtonElement>(null);
  const goOn = useRef<HTMLButtonElement>(null);
  useEffect(() => goOn.current?.focus(), []);

  const onKeyDown = (event: KeyboardEvent) => {
    if(event.repeat && event.key !== "Tab") {
      // The Enter that brought the question may still be held.
      event.preventDefault();
    } else if(event.key === "Escape") {
      event.preventDefault();
      onAnswer(false);
    } else if(event.key === "Tab") {
      // The focus stays on the two buttons.
      event.preventDefault();
      (document.activeElement === goOn.current ? cancel : goOn).current?.focus();
    }
  };

  return (
    <div className="question-back" onKeyDown={onKeyDown}>
      <div className="question" role="alertdialog" aria-modal="true" aria-labelledby="question-title" aria-describedby="question-text">
        <h2 id="question-title">{title}</h2>
        <p id="question-text">{text}</p>
        <div className="question-buttons">
          <button type="button" className="button" ref={cancel} onClick={() => onAnswer(false)}>{cancelText || "Keep playing"}</button>
          <button type="button" className="button button-primary" ref={goOn} onClick={() => onAnswer(true)}>{action}</button>
        </div>
      </div>
    </div>
  );
}
