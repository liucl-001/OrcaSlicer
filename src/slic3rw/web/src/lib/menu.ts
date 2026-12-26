// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.
//
// The one thing a right click on the canvas can produce: a list of items and where the list goes.
// Keeping both here, out of the component, means the menu's contents can be asserted without a
// browser, and a page cannot quietly grow a second, different context menu of its own.

export interface MenuItem {
  /** What the workbench does when this is picked. */
  id: string
  /** Message key of the label. */
  key: string
  /** Method that has to exist before the item can do anything; the label says so when set. */
  needs?: string
  disabled?: boolean
  /** Drawn before this item, grouping the items above from the ones below. */
  separator?: boolean
  /** Painted in the warning colour: this one throws work away. */
  danger?: boolean
}

/** Where a popup of `width`×`height` goes so that it stays on screen with the cursor at `x`,`y`.
 *  Menus open down-and-right of the pointer and flip when they would run off the edge, which is what
 *  the wx popup does at the bottom of the screen. */
export function menuPlacement(
  x: number,
  y: number,
  width: number,
  height: number,
  viewport: { width: number; height: number },
  margin = 4,
): { left: number; top: number } {
  const left = x + width + margin > viewport.width ? Math.max(margin, x - width) : x
  const top = y + height + margin > viewport.height ? Math.max(margin, y - height) : y
  return { left, top }
}

/** The canvas menu for an object. Its items are the object-level actions the service already has,
 *  plus the two it does not, kept visible and disabled so the gap stays on screen (the same rule the
 *  tool column follows). */
export function objectMenu(busy: boolean): MenuItem[] {
  return [
    { id: 'duplicate', key: 'menu.duplicate', disabled: busy },
    { id: 'center', key: 'menu.center', disabled: busy },
    { id: 'drop', key: 'menu.drop', disabled: busy },
    { id: 'remove', key: 'menu.remove', disabled: busy, danger: true, separator: true },
    { id: 'split', key: 'menu.split', needs: 'object.split', disabled: true, separator: true },
    { id: 'layerheight', key: 'menu.layerheight', needs: 'layer.edit', disabled: true },
  ]
}

/** The menu on empty canvas: the ways to get something onto the plate, which is the only thing a
 *  click on nothing can mean. */
export function blankMenu(busy: boolean): MenuItem[] {
  return [
    { id: 'add', key: 'menu.add', disabled: busy },
    { id: 'arrange', key: 'menu.arrange', disabled: busy },
    { id: 'addplate', key: 'menu.addplate', disabled: busy, separator: true },
  ]
}
