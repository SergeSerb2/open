// The eight cloths of the balloon: the colors a new Space can have, each with
// its name. The browser makes the light and the dark sidebar from the one
// color (space_theme.h). brand/lift/tokens.py proves the contrast.
export const cloths = {
  Dawn: '#ec6a9c',
  Flame: '#ff5e0a',
  Sun: '#f9b939',
  Meadow: '#2b7d44',
  Lagoon: '#10d6c6',
  Sky: '#5ca4e0',
  Dusk: '#6941ea',
  Canvas: '#ccbb86',
};

// One radio button per cloth, named `color`. tokens.css styles .open-cloths.
export function clothPicker(selected: string, picked: (color: string) => void = () => {}) {
  const picker = document.createElement('fieldset');
  picker.className = 'open-cloths';
  picker.ariaLabel = 'Space color';
  for (const [name, color] of Object.entries(cloths)) {
    const label = document.createElement('label');
    const input = document.createElement('input');
    input.type = 'radio';
    input.name = 'color';
    input.value = color;
    input.defaultChecked = color === selected;
    input.style.backgroundColor = color;
    input.onchange = () => picked(color);
    label.append(input, name);
    picker.append(label);
  }
  return picker;
}
