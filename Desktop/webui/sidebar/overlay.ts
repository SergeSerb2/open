import {Glance, GlanceAction, GlancePageCallbackRouter} from './sidebar.mojom-webui.js';

const glance = Glance.getRemote();
const page = new GlancePageCallbackRouter();
page.confirmClose.addListener(pending => {
  document.querySelector('#close')!.toggleAttribute('waitconfirmation', pending);
});
glance.observe(page.$.bindNewPipeAndPassRemote());
document.querySelector<HTMLButtonElement>('#split')!.disabled = location.hash === '#limit';
document.addEventListener('click', event => {
  const button = (event.target as Element).closest('button');
  if (!button && (event.target as Element).closest('nav')) {
    return;
  }
  const action = button?.id === 'expand' ? GlanceAction.kExpand :
      button?.id === 'split' ? GlanceAction.kSplit : GlanceAction.kClose;
  glance.run(action);
});
