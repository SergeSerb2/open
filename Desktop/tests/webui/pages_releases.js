// A test entry. It is not a release, and it says so.
const change = (kind, text, more) => ({kind, title: 'Test: ' + text, ...(more && {text: more})});
export const RELEASES = [
  {version: '0.0.1', date: '2026-12-22', kind: 'fix', title: 'A small test repair', summary: '', changes: [change('fixed', 'one small repair')]},
  {version: '0.0.0', date: '2026-12-20', kind: 'feature', title: 'A test flight', summary: 'This is a test entry, not a release. It shows how a release will look when there is one.', changes: [
    change('new', 'a color for every Space', 'Pick one of eight cloths, and the whole window wears it.'),
    change('new', 'peek at a link', 'Hold Shift and click. The page comes up on top of the one you are reading, and Esc sends it back.'),
    change('better', 'a calmer sidebar', 'Rows keep their place while you drag a tab between them.'),
    change('better', 'four pages side by side', 'Split View now holds up to four, and each one keeps its size.'),
    change('fixed', 'a folder keeps its icon after a restart'),
    change('fixed', 'Esc closes the command bar in every page', 'It did not on pages that use Esc for themselves.'),
    change('fixed', 'the sun is round again'),
  ]},
];
