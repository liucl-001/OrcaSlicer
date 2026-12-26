// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

// Extrusion roles and their colours, matching the wx Preview legend (GLCanvas3D's colour map) so a
// path that reads as an outer wall here reads the same way there. The names are the service's own role
// names — one table, both sides told apart by nothing but a string. The words for them are message
// keys (`role.<name>`) in lib/i18n.ts: a legend is text, and text is translated.

export interface RoleStyle {
  name: string
  colour: string
}

/** Order matters: this is the order the legend lists them in, wall first then infill then the rest,
 *  the same way the sliced result is described in the wx legend. */
export const ROLE_STYLES: RoleStyle[] = [
  { name: 'external_perimeter', colour: '#ff6b6b' },
  { name: 'perimeter', colour: '#ffd166' },
  { name: 'overhang_perimeter', colour: '#f77f00' },
  { name: 'solid_infill', colour: '#4c8bf5' },
  { name: 'top_solid_infill', colour: '#6ba8ff' },
  { name: 'bottom_surface', colour: '#3a7bd5' },
  { name: 'internal_infill', colour: '#ffb703' },
  { name: 'bridge_infill', colour: '#9b59b6' },
  { name: 'internal_bridge_infill', colour: '#b07cc6' },
  { name: 'gap_fill', colour: '#e67e22' },
  { name: 'ironing', colour: '#b0b6c0' },
  { name: 'skirt', colour: '#9aa3b0' },
  { name: 'brim', colour: '#7f8c8d' },
  { name: 'support_material', colour: '#54d38a' },
  { name: 'support_material_interface', colour: '#2ecc71' },
  { name: 'support_transition', colour: '#27ae60' },
  { name: 'wipe_tower', colour: '#f1c40f' },
  { name: 'custom', colour: '#ffffff' },
  { name: 'mixed', colour: '#95a5a6' },
]

const BY_NAME = new Map(ROLE_STYLES.map((style) => [style.name, style]))

/** A colour for a role the table does not know. Deterministic, so an unknown role keeps one colour
 *  across reloads instead of flickering between them. */
function fallback(id: number): string {
  const hue = (id * 47) % 360
  return `hsl(${hue}, 65%, 62%)`
}

export function roleStyle(name: string, id: number): RoleStyle {
  return BY_NAME.get(name) ?? { name, colour: fallback(id) }
}

/** The legend for the roles the sliced result actually contains, in table order. Any role the
 *  service reported but the table does not know is appended rather than dropped. */
export function legendFor(roles: { id: number; name: string }[]): (RoleStyle & { id: number })[] {
  const present = new Map(roles.map((role) => [role.name, role.id]))
  const out: (RoleStyle & { id: number })[] = []
  for (const style of ROLE_STYLES) {
    const id = present.get(style.name)
    if (id === undefined) continue
    out.push({ ...style, id })
    present.delete(style.name)
  }
  for (const [name, id] of present) out.push({ ...roleStyle(name, id), id })
  return out
}

