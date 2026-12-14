import {Glance, GlanceAction} from './sidebar.mojom-webui.js';

const glance = Glance.getRemote();
document.querySelector<HTMLButtonElement>('#split')!.disabled = location.hash === '#limit';
document.addEventListener('click', event => {
  const button = (event.target as Element).closest('button');
  const action = button?.id === 'expand' ? GlanceAction.kExpand :
      button?.id === 'split' ? GlanceAction.kSplit : GlanceAction.kClose;
  glance.run(action);
});
