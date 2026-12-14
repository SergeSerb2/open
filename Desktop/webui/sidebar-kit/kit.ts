// Open Desktop sidebar style kit: view switches.
//   ?theme=light (default) | dark    -> scheme attribute; tokens.css picks
//                                        colors with light-dark() from it.
//   ?state=default (default) | essentials
//                                     -> state attribute; sidebar.css shows the
//                                        Essentials grid only in "essentials".
// Any other value, or any other parameter, is an error.

const kOptions = {
  theme: ["light", "dark"],
  state: ["default", "essentials"],
} as const;
type Param = keyof typeof kOptions;

function isParam(name: string): name is Param {
  return Object.hasOwn(kOptions, name);
}

const params = new URLSearchParams(location.search);
for (const name of params.keys()) {
  if (!isParam(name)) {
    throw new Error(`sidebar-kit: unknown parameter "${name}"; use theme or state`);
  }
}

function read(name: Param): string {
  const allowed: readonly string[] = kOptions[name];
  const value = params.get(name) ?? allowed[0];
  if (!allowed.includes(value)) {
    throw new Error(`sidebar-kit: unknown ${name} "${value}"; use ${allowed.join(" or ")}`);
  }
  return value;
}

const root = document.documentElement;
root.setAttribute("scheme", read("theme"));
root.setAttribute("state", read("state"));
