// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

// The view controls are checked as behaviour, not as pixels: which press turns the camera, and —
// the reason this replaced three's OrbitControls — that no press means no movement, even when a
// release never arrives.

import { describe, expect, it } from 'vitest'
import * as THREE from 'three'
import { ViewOrbit } from '../src/lib/view-orbit'

function makeView() {
  const host = document.createElement('div')
  // jsdom reports 0 for layout; the gesture maths divides by the canvas height.
  Object.defineProperty(host, 'clientHeight', { value: 600, configurable: true })
  document.body.appendChild(host)
  const camera = new THREE.PerspectiveCamera(45, 1.4, 0.5, 5000)
  camera.up.set(0, 0, 1)
  camera.position.set(300, -200, 250)
  const orbit = new ViewOrbit(camera, host)
  orbit.target.set(110, 110, 30)
  orbit.update()
  return { host, camera, orbit }
}

function pointer(type: string, x: number, y: number, init: MouseEventInit = {}) {
  // jsdom ships no PointerEvent; the controls only read the fields MouseEvent also carries.
  return new MouseEvent(type, { clientX: x, clientY: y, bubbles: true, cancelable: true, ...init }) as unknown as PointerEvent
}

describe('the view controls', () => {
  it('orbits while the left button is held', () => {
    const { host, camera, orbit } = makeView()
    const before = camera.position.clone()
    host.dispatchEvent(pointer('pointerdown', 400, 300, { button: 0, buttons: 1 }))
    window.dispatchEvent(pointer('pointermove', 520, 300, { buttons: 1 }))
    expect(camera.position.distanceTo(before)).toBeGreaterThan(1)
    window.dispatchEvent(pointer('pointerup', 520, 300, { button: 0 }))
    orbit.dispose()
  })

  it('pans on the right button and leaves the distance alone', () => {
    const { host, camera, orbit } = makeView()
    const before = camera.position.clone()
    host.dispatchEvent(pointer('pointerdown', 400, 300, { button: 2, buttons: 2 }))
    window.dispatchEvent(pointer('pointermove', 500, 340, { buttons: 2 }))
    expect(orbit.target.x).not.toBeCloseTo(110, 3)
    expect(camera.position.distanceTo(orbit.target)).toBeCloseTo(before.distanceTo(new THREE.Vector3(110, 110, 30)), 3)
    window.dispatchEvent(pointer('pointerup', 500, 340, { button: 2 }))
    orbit.dispose()
  })

  it('ignores a bare mouse move with no button down', () => {
    const { camera, orbit } = makeView()
    const before = camera.position.clone()
    window.dispatchEvent(pointer('pointermove', 700, 120, { buttons: 0 }))
    expect(camera.position.distanceTo(before)).toBe(0)
    orbit.dispose()
  })

  it('stops turning when the release is lost and the next move carries no button', () => {
    // This is the regression the hand-written controls exist for: three's OrbitControls stays in its
    // rotate state when a release never reaches it, and from then on the bare mouse turns the camera.
    const { host, camera, orbit } = makeView()
    host.dispatchEvent(pointer('pointerdown', 400, 300, { button: 0, buttons: 1 }))
    window.dispatchEvent(pointer('pointermove', 460, 300, { buttons: 1 }))
    const afterDrag = camera.position.clone()
    window.dispatchEvent(pointer('pointermove', 500, 200, { buttons: 0 }))
    expect(camera.position.distanceTo(afterDrag)).toBe(0)
    window.dispatchEvent(pointer('pointermove', 520, 220, { buttons: 0 }))
    expect(camera.position.distanceTo(afterDrag)).toBe(0)
    orbit.dispose()
  })

  it('does not orbit while a part drag has switched it off', () => {
    const { host, camera, orbit } = makeView()
    const before = camera.position.clone()
    orbit.enabled = false
    host.dispatchEvent(pointer('pointerdown', 400, 300, { button: 0, buttons: 1 }))
    window.dispatchEvent(pointer('pointermove', 520, 300, { buttons: 1 }))
    expect(camera.position.distanceTo(before)).toBe(0)
    orbit.dispose()
  })

  it('leaves the press to a gizmo handle under the pointer', () => {
    const { host, camera, orbit } = makeView()
    const before = camera.position.clone()
    orbit.blockedByGizmo = () => true
    host.dispatchEvent(pointer('pointerdown', 400, 300, { button: 0, buttons: 1 }))
    window.dispatchEvent(pointer('pointermove', 520, 300, { buttons: 1 }))
    expect(camera.position.distanceTo(before)).toBe(0)
    orbit.dispose()
  })

  it('zooms with the wheel and keeps the target', () => {
    const { host, camera, orbit } = makeView()
    const distance = camera.position.distanceTo(orbit.target)
    host.dispatchEvent(new WheelEvent('wheel', { deltaY: 120, bubbles: true, cancelable: true }))
    expect(camera.position.distanceTo(orbit.target)).toBeGreaterThan(distance)
    expect(orbit.target.distanceTo(new THREE.Vector3(110, 110, 30))).toBe(0)
    orbit.dispose()
  })
})
