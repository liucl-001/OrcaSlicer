import * as THREE from 'three'

/**
 * The canvas view controls: orbit on the left button, pan on the right and middle ones, wheel to
 * zoom — the mapping the wx canvas uses, so a hand coming from it finds the same gestures.
 *
 * This is written here instead of taking three's `OrbitControls` because of how that one keeps its
 * gesture: the pointer that started a drag lives in a private state machine that only leaves a
 * gesture when a release reaches its own canvas. Every release it never sees — the pointer leaving
 * the window, the webview swallowing it, an automated probe that synthesised the press — leaves it
 * in rotate, and from then on **every bare mouse move turns the camera**. That is the report "the
 * view follows the mouse while no button is held", and it cannot be cleared from outside. Here one
 * rule decides everything: a view change needs the button still down, checked on every move, or the
 * gesture ends on the spot.
 */
export class ViewOrbit {
  /** What the camera looks at, the same field name the rest of the app already uses. */
  readonly target = new THREE.Vector3()
  /** Off while a part is being dragged, so one press has one meaning. */
  enabled = true
  /** A press that lands on a transform handle belongs to the handle, not to the view. */
  blockedByGizmo: (() => boolean) | null = null

  private gesture: 'rotate' | 'pan' | null = null
  private readonly last = new THREE.Vector2()
  private readonly camera: THREE.PerspectiveCamera
  private readonly element: HTMLElement

  constructor(camera: THREE.PerspectiveCamera, element: HTMLElement) {
    this.camera = camera
    this.element = element
    element.addEventListener('pointerdown', this.onDown)
    element.addEventListener('wheel', this.onWheel, { passive: false })
    // The move and the release go on the window: a drag that leaves the canvas must still be
    // followed out and still end, and a release outside it must end the gesture rather than leave
    // the view turning under a bare mouse.
    window.addEventListener('pointermove', this.onMove)
    window.addEventListener('pointerup', this.onUp)
    window.addEventListener('pointercancel', this.onUp)
    window.addEventListener('blur', this.onUp)
  }

  dispose() {
    this.element.removeEventListener('pointerdown', this.onDown)
    this.element.removeEventListener('wheel', this.onWheel)
    window.removeEventListener('pointermove', this.onMove)
    window.removeEventListener('pointerup', this.onUp)
    window.removeEventListener('pointercancel', this.onUp)
    window.removeEventListener('blur', this.onUp)
  }

  /**
   * Aim the camera at the target. Safe to call every frame: the orbit angles are always read back
   * from the camera, so a position set from outside (`fit`, a named view) is used as-is.
   */
  update() {
    this.camera.lookAt(this.target)
    this.camera.updateMatrix()
  }

  private readonly onDown = (event: PointerEvent) => {
    if (!this.enabled || this.gesture !== null) return
    // Right and middle pan; left orbits. A gizmo handle under the pointer wins.
    const gesture = event.button === 0 ? 'rotate' : event.button === 1 || event.button === 2 ? 'pan' : null
    if (gesture === null) return
    if (this.blockedByGizmo?.()) return
    this.gesture = gesture
    this.last.set(event.clientX, event.clientY)
  }

  private readonly onMove = (event: PointerEvent) => {
    if (this.gesture === null) return
    if (!this.enabled) {
      this.end()
      return
    }
    // The one rule: no button held means no view change. This is what a lost release cannot break.
    const mask = this.gesture === 'rotate' ? 1 : 6
    if ((event.buttons & mask) === 0) {
      this.end()
      return
    }
    const dx = event.clientX - this.last.x
    const dy = event.clientY - this.last.y
    this.last.set(event.clientX, event.clientY)
    if (dx === 0 && dy === 0) return
    if (this.gesture === 'rotate') this.rotate(dx, dy)
    else this.pan(dx, dy)
    this.update()
  }

  private readonly onUp = () => this.end()

  private end() {
    this.gesture = null
  }

  private readonly onWheel = (event: WheelEvent) => {
    if (!this.enabled) return
    event.preventDefault()
    const { radius, phi, theta } = this.angles()
    // One notch, 10% closer or further — the step a scroll wheel gives everywhere else.
    const step = event.deltaY > 0 ? 1.1 : 1 / 1.1
    this.place(clamp(radius * step, 5, 6000), phi, theta)
  }

  private rotate(dx: number, dy: number) {
    const { phi, theta, radius } = this.angles()
    // A drag across the full canvas height is a half turn, which is the speed the wx canvas orbits at.
    const turn = Math.PI / Math.max(this.element.clientHeight, 1)
    this.place(radius, clamp(phi - dy * turn, 0.02, Math.PI - 0.02), theta - dx * turn)
  }

  private pan(dx: number, dy: number) {
    const { radius } = this.angles()
    const height = Math.max(this.element.clientHeight, 1)
    // The plate should follow the cursor one-to-one at the depth of the target.
    const distance = (2 * radius * Math.tan((this.camera.fov * Math.PI) / 360)) / height
    const right = new THREE.Vector3().setFromMatrixColumn(this.camera.matrix, 0)
    const up = new THREE.Vector3().setFromMatrixColumn(this.camera.matrix, 1)
    // Both the target and the eye move: panning the target alone would swing the camera around it
    // and change the distance under a gesture that is supposed to slide the view sideways.
    const shift = new THREE.Vector3()
      .addScaledVector(right, -dx * distance)
      .addScaledVector(up, dy * distance)
    this.target.add(shift)
    this.camera.position.add(shift)
    this.update()
  }

  /** Put the camera on an orbit pose around the target and aim it there. */
  private place(radius: number, phi: number, theta: number) {
    const { up, side, forward } = this.basis()
    const sinPhi = Math.sin(phi)
    this.camera.position
      .copy(this.target)
      .addScaledVector(up, radius * Math.cos(phi))
      .addScaledVector(side, radius * sinPhi * Math.cos(theta))
      .addScaledVector(forward, radius * sinPhi * Math.sin(theta))
    this.update()
  }

  /** Read the camera's orbit angles around the target. */
  private angles() {
    const offset = this.camera.position.clone().sub(this.target)
    const radius = offset.length() || 1
    const { up, side, forward } = this.basis()
    const along = clamp(offset.dot(up) / radius, -1, 1)
    return {
      radius,
      phi: Math.acos(along),
      theta: Math.atan2(offset.dot(forward), offset.dot(side)),
    }
  }

  /** An orthonormal frame around the camera's up axis, so a top view orbits around itself. */
  private basis() {
    const up = this.camera.up.clone().normalize()
    const helper = Math.abs(up.x) > 0.9 ? new THREE.Vector3(0, 1, 0) : new THREE.Vector3(1, 0, 0)
    const side = new THREE.Vector3().crossVectors(up, helper).normalize()
    const forward = new THREE.Vector3().crossVectors(up, side).normalize()
    return { up, side, forward }
  }
}

function clamp(value: number, min: number, max: number) {
  return Math.min(Math.max(value, min), max)
}
