// Copyright 2026 The Open Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "open/adblock/renderer/page_script.h"

namespace open_desktop::adblock {

std::string_view AdBlockClassIdObserverScript() {
  return R"JS((() => {
  'use strict';
  const binding = globalThis.__openAdBlock;
  // A form or an image can put its own name over a property of a form or of
  // the document (<input name="id">). Read through the prototypes of this
  // world: the page cannot reach them.
  const getter = (type, name) => {
    const get = Object.getOwnPropertyDescriptor(type.prototype, name).get;
    return target => get.call(target);
  };
  const classesOf = getter(Element, 'classList');
  const idOf = getter(Element, 'id');
  const typeOf = getter(Node, 'nodeType');
  const hiddenOf = getter(Document, 'hidden');
  const walk = Document.prototype.createTreeWalker.bind(document);
  const addListener = EventTarget.prototype.addEventListener;
  const removeListener = EventTarget.prototype.removeEventListener;
  const root = getter(Document, 'documentElement')(document);
  if (!binding || !root) return;
  const seenClasses = new Set();
  const seenIds = new Set();
  const classes = [];
  const ids = [];
  let classOffset = 0;
  let idOffset = 0;
  let timer = 0;
  let workTimer = 0;
  let tokenCharacters = 0;
  let collecting = true;
  let observing = false;
  let paused = false;
  let listening = false;
  let head = null;
  let tail = null;
  // Retain the walker and the class/ID position when one task yields.
  let active = null;
  const detachVisibility = () => {
    if (listening) {
      removeListener.call(document, 'visibilitychange', onVisibilityChange);
      listening = false;
    }
  };
  const pause = () => {
    if (observing) {
      observer.disconnect();
      observing = false;
    }
    clearTimeout(workTimer);
    workTimer = 0;
    clearTimeout(timer);
    timer = 0;
    head = tail = active = null;
  };
  const stopCollecting = () => {
    collecting = false;
    if (observing) {
      observer.disconnect();
      observing = false;
    }
    clearTimeout(workTimer);
    workTimer = 0;
    head = tail = active = null;
  };
  const add = (token, seen, pending) => {
    if (!collecting) return;
    if (!token || token.length > 2048 || seen.has(token)) return;
    // Bound document-lifetime sets and queues, including tokens that match
    // no filter. These caps are separate from the 64 inserted-sheet limit.
    if (seenClasses.size + seenIds.size >= 65536 ||
        tokenCharacters + token.length > 4 * 1024 * 1024) {
      stopCollecting();
      return;
    }
    seen.add(token);
    pending.push(token);
    tokenCharacters += token.length;
  };
  // This is a task budget, not a document limit. Exhaustion only yields.
  const spend = budget => {
    if (!budget.steps) return false;
    --budget.steps;
    return true;
  };
  const scan = (element, subtree) => ({
    element, classIndex: 0, phase: 0,
    walker: subtree ? walk(element, NodeFilter.SHOW_ELEMENT) : null
  });
  const collectElement = (state, budget) => {
    if (!state.phase) {
      if (!spend(budget)) return false;
      state.phase = 1;
    }
    const list = classesOf(state.element);
    while (state.classIndex < list.length) {
      if (!spend(budget)) return false;
      add(list[state.classIndex++], seenClasses, classes);
      if (!collecting) return false;
    }
    if (!spend(budget)) return false;
    add(idOf(state.element), seenIds, ids);
    return collecting;
  };
  const compact = (queue, offset) => {
    if (offset >= queue.length) {
      queue.length = 0;
      return 0;
    }
    if (offset >= 500 && offset * 2 >= queue.length) {
      queue.splice(0, offset);
      return 0;
    }
    return offset;
  };
  const flush = () => {
    timer = 0;
    if (hiddenOf(document)) return;
    const nextClasses = classes.slice(classOffset, classOffset + 500);
    const nextIds = ids.slice(idOffset, idOffset + 500 - nextClasses.length);
    let result = 1;
    if (nextClasses.length + nextIds.length) {
      // The number of tokens taken, classes first. The rest goes next time.
      result = binding.report(nextClasses, nextIds);
      if (result > 0) {
        const taken = Math.min(result, nextClasses.length);
        classOffset = compact(classes, classOffset + taken);
        idOffset = compact(ids, idOffset + (result - taken));
      }
    }
    if (result < 0) {
      stopCollecting();
      detachVisibility();
      classes.length = ids.length = 0;
      classOffset = idOffset = 0;
      seenClasses.clear();
      seenIds.clear();
    } else if (classOffset < classes.length || idOffset < ids.length) {
      schedule();
    } else if (!collecting) {
      detachVisibility();
    }
  };
  const schedule = () => {
    if (!timer && !hiddenOf(document) &&
        (classOffset < classes.length || idOffset < ids.length)) {
      timer = setTimeout(flush, 100);
    }
  };
  const drain = () => {
    workTimer = 0;
    if (hiddenOf(document)) return;
    const budget = {steps: 65536};
    while (collecting && budget.steps) {
      if (active) {
        if (!collectElement(active, budget)) break;
        const element = active.walker && active.walker.nextNode();
        if (element) {
          active.element = element;
          active.classIndex = active.phase = 0;
        } else {
          active = null;
        }
        continue;
      }
      if (!head) break;
      if (head.recordIndex === head.records.length) {
        head = head.next;
        if (!head) tail = null;
        continue;
      }
      const record = head.records[head.recordIndex];
      if (!spend(budget)) break;
      if (record.type === 'attributes') {
        ++head.recordIndex;
        active = scan(record.target, false);
      } else if (head.nodeIndex < record.addedNodes.length) {
        const node = record.addedNodes[head.nodeIndex++];
        if (typeOf(node) === Node.ELEMENT_NODE) active = scan(node, true);
      } else {
        ++head.recordIndex;
        head.nodeIndex = 0;
      }
    }
    schedule();
    if (collecting && (active || head)) {
      workTimer = setTimeout(drain, 0);
    } else if (!collecting && classOffset >= classes.length &&
               idOffset >= ids.length) {
      detachVisibility();
    }
  };
  const observer = new MutationObserver(records => {
    if (!collecting || hiddenOf(document)) return;
    // Linked batches retain MutationRecord and addedNodes positions without
    // copying an unbounded subtree into another array.
    const batch = {records, recordIndex: 0, nodeIndex: 0, next: null};
    if (tail) tail.next = batch;
    else head = batch;
    tail = batch;
    if (!workTimer) workTimer = setTimeout(drain, 0);
  });
  const start = () => {
    // Native startup runs on the first idle task after DOMContentLoaded. Read
    // existing parser/inline-script elements once before watching mutations.
    active = scan(root, true);
    drain();
    // Observe before the first yielded task: parser/SPA changes during the
    // remaining initial scan must also be queued, even if the walker saw them.
    if (collecting && !observing && !hiddenOf(document)) {
      observer.observe(root, {subtree: true, childList: true,
                              attributes: true, attributeFilter: ['class', 'id']});
      observing = true;
    }
    schedule();
  };
  const onVisibilityChange = () => {
    if (hiddenOf(document)) {
      paused = true;
      pause();
      return;
    }
    if (!paused) return;
    paused = false;
    if (collecting) {
      start();
    }
    if (classOffset < classes.length || idOffset < ids.length) {
      clearTimeout(timer);
      timer = 0;
      flush();
    } else if (!collecting) {
      detachVisibility();
    }
  };
  addListener.call(document, 'visibilitychange', onVisibilityChange);
  listening = true;
  if (hiddenOf(document)) {
    paused = true;
  } else {
    start();
  }
})())JS";
}

}  // namespace open_desktop::adblock
