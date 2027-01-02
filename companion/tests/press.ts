// Presses a button of a view without a DOM: the views under test have no state of their own, so
// their element tree can be walked and the button's handler called.

import { isValidElement, type ReactNode } from "react";

interface Props {
  children?: ReactNode;
  type?: string;
  disabled?: boolean;
  onClick?: () => void;
  onSubmit?: (event: { preventDefault: () => void }) => void;
}

interface Button {
  text: string;
  props: Props;
  form: Props | null;
}

const text = (node: ReactNode): string => {
  if (typeof node === "string" || typeof node === "number") return String(node);
  if (Array.isArray(node)) return node.map(text).join("");
  return "";
};

function buttons(node: ReactNode, form: Props | null = null): Button[] {
  if (Array.isArray(node)) return node.flatMap((child: ReactNode) => buttons(child, form));
  if (!isValidElement<Props>(node)) return [];
  const { type, props } = node;
  if (typeof type === "function") return buttons((type as (props: Props) => ReactNode)(props), form);
  if (type === "button") return [{ text: text(props.children), props, form }];
  return buttons(props.children, type === "form" ? props : form);
}

/** Presses the `nth` button called `name`. */
export function press(view: ReactNode, name: string, nth = 0): void {
  const found = buttons(view).filter((button) => button.text === name)[nth];
  if (!found) throw new Error(`There is no button "${name}" number ${nth}.`);
  const { props, form } = found;
  if (props.disabled) throw new Error(`The button "${name}" is disabled.`);
  if (props.type === "submit") form?.onSubmit?.({ preventDefault: () => {} });
  else props.onClick?.();
}
