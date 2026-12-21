import type { ReactNode } from "react";

type ModalProps = {
  title: string;
  subtitle?: string;
  onClose?: () => void;
  children: ReactNode;
  footer?: ReactNode;
  wide?: boolean;
};

export function Modal({ title, subtitle, onClose, children, footer, wide }: ModalProps) {
  return (
    <div className="plugin-modal-backdrop" role="presentation">
      <section
        className={`plugin-modal${wide ? " plugin-modal-wide" : ""}`}
        role="dialog"
        aria-modal="true"
        aria-label={title}
      >
        <header className="plugin-modal-head">
          <div>
            <h2>{title}</h2>
            {subtitle ? <p>{subtitle}</p> : null}
          </div>
          {onClose ? (
            <button className="btn btn-ghost" type="button" onClick={onClose}>
              Close
            </button>
          ) : null}
        </header>
        <div className="plugin-modal-body">{children}</div>
        {footer ? <footer className="plugin-modal-foot">{footer}</footer> : null}
      </section>
    </div>
  );
}
