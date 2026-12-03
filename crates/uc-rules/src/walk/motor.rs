//! WP-F8 §4.3–§4.7: one Walking tick of one walker, in its frame, against its contact set.
//!
//! 0. **The law**: grounded when the walker was grounded, gravity pulls toward −Z and its support is still valid (live
//!    owner and generation, a member, the stored endpoint in force, walkable at the end pose, its transport within
//!    `V_sup`); airborne otherwise.
//! 1. **Grounded**: `u = vel − v_old`; the horizontal inertia step toward `v_des` (F8-5); `u_z ← ρ`, the support plane's
//!    rise along the motion (F8-20); a jump; `vel ← u + v_sup` fitted to the limits along the slope.
//! 2. **Airborne**: `vel ← vel + g`, saturated per axis.
//! 3. **Move**: under the grounded law the support's transport is swept first (it stops at the skin on newly met
//!    geometry), then Phase A — the walker's own move, at most four iterations of sweep, backoff and the bounded
//!    response (`solve`), with the step-up as the only way up.
//! 4. **Ground** (§4.6): the probe's one multi-hit query, anchored groups, per-triangle candidates, the vertical
//!    adjustment and its outcomes (unobstructed, obstructed going down, obstructed going up).
//! 5. **Stance** (§4.7) and **the commit check** (§4.5).
//!
//! Every distance decision is the narrow phase's (`sweep`), every committed pose the end of a clear sweep.
use super::geom::{self, V};
use super::input;
use super::query::{self, Geo};
use super::scene::Member;
use super::solve::{self, Con, Problem};
use super::sweep::{self, FaceKey, Frame64, S_PER_MM};
use super::tread;
use crate::broad::{Key, triangle};
use crate::position::{Exact, PER_MM, PER_UM};
use crate::registry::{Support, WalkerPart};
use std::collections::BTreeSet;

/// The transport limit `V_sup ÷ 60`: 600,000,000 s-units per axis per tick (§4.6, finding r11-6).
pub const V_SUP: i128 = 600_000_000;
/// The landing tolerance `τ`, mm (§4.6).
const TAU_MM: f64 = 1.0;

/// One stance's capsule and probe, from the actor's data (§3.1.2).
#[derive(Clone, Copy, Debug)]
pub struct Dims {
    pub r_mm: f64,
    pub h_mm: f64,
    /// The capsule centre above the feet, s-units.
    pub hc: i128,
    /// The leg gap `g = hc − h − r` and the step limit `g_s = g + 0.25 mm`, s-units.
    pub g: i128,
    pub g_s: i128,
    pub r_g_mm: f64,
}
impl Dims {
    pub fn of(s: &uc_pack::actor::Stance) -> Dims {
        let g = i128::from(s.leg_gap_um().unwrap_or(0)) * PER_UM;
        Dims {
            r_mm: f64::from(s.radius_um()) / 1000.0,
            h_mm: f64::from(s.half_segment_um()) / 1000.0,
            hc: i128::from(s.height_collider_um) * PER_UM,
            g,
            g_s: g + PER_MM / 4,
            r_g_mm: f64::from(s.probe_diameter_um()) / 2000.0,
        }
    }
    pub fn centre(&self, feet: Exact) -> Exact {
        [feet[0], feet[1], feet[2] + self.hc]
    }
}

/// The tick's context for one walker.
pub struct Ctx<'a> {
    /// The contact set, one per frame for a pass (stage 5 changes no member; the cost pass).
    pub members: &'a [Member<'a>],
    pub actor: &'a uc_pack::Actor,
    /// µm/s², the walker's frame (stage 2's sample).
    pub gravity: [i64; 3],
    pub tick: u64,
    pub cos_climb: f64,
    /// Whether the walker's move is refused this tick (a carry the links refuse, §4.4).
    pub refused: bool,
    /// The step's grid containment memo (no state; [`query::InsideMemo`]).
    pub memo: query::InsideMemo,
    /// Whether a sweep of the step met the position bound (§9.2: counted with the carry refusals; note i37).
    pub bound_met: std::cell::Cell<bool>,
}

/// What the tick counted (one each per walker-tick, `UcStatus`).
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Counted {
    pub carry_refusal: bool,
    pub overlap: bool,
    pub blocked: bool,
}

/// The walker's mutable state for the tick.
pub struct Walker<'w> {
    pub pos: Exact,
    pub vel: [i64; 3],
    pub part: &'w mut WalkerPart,
}

fn sat(v: i128) -> i64 {
    v.clamp(-i128::from(input::VEL_MAX), i128::from(input::VEL_MAX)) as i64
}
fn add3(a: Exact, b: [i128; 3]) -> Exact {
    [a[0] + b[0], a[1] + b[1], a[2] + b[2]]
}
fn sub3(a: Exact, b: Exact) -> [i128; 3] {
    [a[0] - b[0], a[1] - b[1], a[2] - b[2]]
}
fn to_v(v: [i128; 3]) -> V {
    v.map(|c| c as f64)
}

/// A support's member, its triangle key and its carriage (if any).
fn resolve<'c>(ctx: &'c Ctx, s: &Support) -> Option<(&'c Member<'c>, Key, Option<u32>)> {
    let m = ctx
        .members
        .iter()
        .find(|m| m.section_kind == s.section_kind && m.owner == s.owner && m.generation == s.generation)?;
    let o = m.pack.objects.get(s.object as usize)?;
    if s.endpoint > 1 {
        return None;
    }
    let key = Key { object: s.object, endpoint: s.endpoint as u8, triangle: s.triangle };
    let n = if key.endpoint == 0 { o.triangles.len() } else { o.open_triangles.as_ref()?.len() };
    if key.triangle as usize >= n || o.layer == uc_pack::Layer::Grid {
        return None;
    }
    Some((m, key, m.carriage(s.object)))
}

/// A triangle's vertices in its member's frame at the end (or start) pose, s-units.
fn member_tri(m: &Member, k: Key, end: bool) -> [Exact; 3] {
    let t = triangle(m.pack, k);
    let offset = match m.carriage(k.object) {
        Some(l) => {
            let w = if end { m.carriage_end[l as usize] } else { m.carriage_start[l as usize] };
            Some((m.carriage_axis(l), w))
        }
        None => None,
    };
    t.map(|p| {
        let mut v = p.map(|c| i128::from(c) * PER_MM);
        if let Some((axis, w)) = offset {
            v[axis] += i128::from(w);
        }
        v
    })
}

/// Walkable (F8-2): `n̂ · ẑ_m ≥ cos(maxClimbAngle)` with the full-precision `ẑ_m`.
pub(super) fn walkable(ctx: &Ctx, m: &Member, k: Key) -> bool {
    let up = m.end.up();
    geom::triangle_normal_toward(triangle(m.pack, k), up).is_some_and(|n| geom::dot(n, up) >= ctx.cos_climb)
}

/// A support's transport of a walker-frame point (§4.6): the support-local point taken with the start (`at_start`) or
/// the end pose's inverse, carried out with the end pose minus carried out with the start pose. `None` when a carry
/// refuses.
fn transport(m: &Member, carriage: Option<u32>, p: Exact, at_start: bool) -> Option<[i128; 3]> {
    let (axis, w0, w1) = match carriage {
        Some(l) => (m.carriage_axis(l), i128::from(m.carriage_start[l as usize]), i128::from(m.carriage_end[l as usize])),
        None => (0, 0, 0),
    };
    let mut local = if at_start { m.start.point(p)? } else { m.end.point(p)? };
    local[axis] -= if at_start { w0 } else { w1 };
    let mut e = local;
    e[axis] += w1;
    let mut s = local;
    s[axis] += w0;
    let out_end = m.end.inverse().point(e)?;
    let out_start = m.start.inverse().point(s)?;
    Some(sub3(out_end, out_start))
}

fn within_vsup(t: [i128; 3]) -> bool {
    t.iter().all(|c| c.abs() <= V_SUP)
}

/// A support triangle in the walker's frame at the end pose (s-units) and its unit normal toward +Z.
pub(super) fn support_plane(m: &Member, k: Key) -> Option<([Exact; 3], V)> {
    let back = m.end.inverse();
    let t = member_tri(m, k, true);
    let w = [back.point(t[0])?, back.point(t[1])?, back.point(t[2])?];
    // The exact pack normal carried into the walker's frame (Astra r4 of PR #107, finding 4: walkability's own normal).
    let n = m.end.back_f64(geom::triangle_normal(triangle(m.pack, k))?);
    Some((w, if n[2] < 0.0 { geom::scale(n, -1.0) } else { n }))
}

/// The plane height of `t` (walker frame) at a horizontal position, s-units (binary64).
pub(super) fn plane_z(t: &[Exact; 3], n: V, x: i128, y: i128) -> f64 {
    let dx = (x - t[0][0]) as f64;
    let dy = (y - t[0][1]) as f64;
    t[0][2] as f64 - (n[0] * dx + n[1] * dy) / n[2]
}

/// `z_S(c)`: the support's height at the point of its horizontal footprint nearest `c_xy` (§4.3).
fn z_s(t: &[Exact; 3], n: V, c: Exact) -> f64 {
    // In millimetres rebased on `c` (the certified geometry's units: review r2 of PR #107, finding 1), back to s-units.
    let flat: [V; 3] = t.map(|p| [(p[0] - c[0]) as f64 / S_PER_MM, (p[1] - c[1]) as f64 / S_PER_MM, 0.0]);
    let q = geom::point_triangle([0.0; 3], &flat);
    plane_z(t, n, c[0] + half_away(q[0] * S_PER_MM), c[1] + half_away(q[1] * S_PER_MM))
}

fn half_away(x: f64) -> i128 {
    libm::round(x) as i128
}

/// One sweep of the walker's capsule (or the probe sphere) over every member, merged: the earliest hit (time, its
/// walker-frame normal, face, member, the member-frame contact point in s-units), every start contact.
pub(super) struct Cast {
    pub(super) hit: Option<(f64, V, FaceKey, usize, Exact, bool)>,
    pub(super) penetrated: Vec<(FaceKey, bool)>,
    pub(super) touching: Vec<Con>,
}

/// The position bound's member ordinal in a [`FaceKey`] (§9.2, note i37): the six faces of the closed box `±2²² mm` that
/// bounds the walker's feet in its frame, in every contact set, fixed. A face's key is `{object: axis, endpoint: 0 for
/// the `+` face, 1 for the `−` face, triangle: 0}`; it sorts after every member's face.
pub const BOUND_MEMBER: u32 = u32::MAX;
/// A bound face's touching band: its feet within `2 δ_h` of the face, s-units.
const BOUND_BAND: i128 = PER_MM / 500;

/// The position bound as six fixed half-spaces of the feet (§9.2, note i37; Astra r5 of PR #107, findings 1–3): the
/// feet `feet` moving by `d` meet the face `±B` of an axis where they leave it, at `t = s ÷ o` (`s` the feet's exact
/// distance inside it, `o` their outward displacement, `o > s`), the earliest by `t`, ties by axis and side; a face whose
/// distance is within the band is a touching contact of allowance `s` (never beyond the bound). Normals point inward.
fn bound_faces(feet: Exact, d: [i128; 3]) -> (Option<(f64, V, FaceKey, Exact)>, Vec<Con>) {
    let b = i128::from(super::POSITION_MAX_MM) * PER_MM;
    let mut hit: Option<(i128, i128, usize, i128)> = None;
    let mut touching = Vec::new();
    for i in 0..3 {
        for sign in [1i128, -1] {
            let s = b - sign * feet[i];
            // Feet beyond a face meet nothing of it: only a caller outside the motor asks there (the seat exit's
            // candidates, which bound their final feet themselves); the motor's feet never leave the box.
            if s < 0 {
                continue;
            }
            let mut n = [0.0; 3];
            n[i] = -(sign as f64);
            let face = FaceKey { member: BOUND_MEMBER, key: Key { object: i as u32, endpoint: u8::from(sign < 0), triangle: 0 }, face: 1 };
            if s <= BOUND_BAND {
                touching.push(Con { n_w: n, n_m: n, carry: Default::default(), a: s as f64, key: (face.member, face.key, face.face), delta: 0.0 });
            }
            let o = sign * d[i];
            // The earliest crossing, compared exactly (`s₁ ÷ o₁ < s₂ ÷ o₂`; `s < 2²³ · 3.6 · 10⁶`, `o < 2³⁴`).
            if o > s && hit.is_none_or(|(s2, o2, ..)| s * o2 < s2 * o) {
                hit = Some((s, o, i, sign));
            }
        }
    }
    let hit = hit.map(|(s, o, i, sign)| {
        let mut n = [0.0; 3];
        n[i] = -(sign as f64);
        let face = FaceKey { member: BOUND_MEMBER, key: Key { object: i as u32, endpoint: u8::from(sign < 0), triangle: 0 }, face: 1 };
        let contact: Exact = std::array::from_fn(|j| if j == i { sign * b } else { feet[j] + d[j] * s / o });
        (s as f64 / o as f64, n, face, contact)
    });
    (hit, touching)
}

pub(super) fn cast(ctx: &Ctx, dims: &Dims, feet: Exact, d: [i128; 3], geo: Geo, overlap: &BTreeSet<FaceKey>) -> Option<Cast> {
    let (centre, h_mm, r_mm) = (dims.centre(feet), dims.h_mm, dims.r_mm);
    let mut out = Cast { hit: None, penetrated: Vec::new(), touching: Vec::new() };
    // Every member classified first, so the opposing-pair rule pairs touching faces across the whole contact set, in the
    // walker's frame, as the solver does (§4.5 clause (i); Astra r3 of PR #107, finding 10).
    let mut queried = Vec::new();
    for (mi, m) in ctx.members.iter().enumerate() {
        if !query::local(m, centre, d, h_mm + r_mm) {
            continue;
        }
        let q = query::carry(m, centre, d, h_mm, r_mm)?;
        let hull = query::hull_active_in(m, &q, &ctx.memo);
        let tris = query::gather(m, &q, geo, overlap, hull);
        if tris.is_empty() {
            continue;
        }
        let f = Frame64::of(&q);
        let c = sweep::Classified::of(&f, &tris);
        queried.push((mi, f, tris, c));
    }
    // The position bound's faces (§9.2, note i37), classified with the members' touching faces: the sweep pairs opposing
    // faces over the same contact set as the solver, a touching bound face with `δ = 0` (Astra r6 of PR #107, finding 1).
    let (bound_hit, bound_touching) = bound_faces(feet, d);
    let touching: Vec<(FaceKey, V, f64)> = queried
        .iter()
        .flat_map(|(mi, _, tris, c)| c.touching(tris).map(move |(k, n, delta)| (k, ctx.members[*mi].end.back_f64(n), delta)))
        .chain(bound_touching.iter().map(|c| (FaceKey { member: c.key.0, key: c.key.1, face: c.key.2 }, c.n_w, c.delta)))
        .collect();
    for (mi, f, tris, c) in &queried {
        let (mi, m) = (*mi, &ctx.members[*mi]);
        let farther = |face: FaceKey, n: V, delta: f64| {
            let n = m.end.back_f64(n);
            touching.iter().any(|&(k, o, dk)| geom::len(geom::add(n, o)) < 1e-6 && (delta, face) > (dk, k))
        };
        let s = sweep::sweep_classified(f, tris, c, &farther);
        let carriage_of = |fk: FaceKey| tris.iter().find(|t| t.face == fk).is_some_and(|t| t.carriage);
        for p in s.penetrated {
            out.penetrated.push((p, carriage_of(p)));
        }
        for (face, n, a, delta) in s.touching {
            out.touching.push(Con {
                n_w: m.end.back_f64(n),
                n_m: n,
                carry: m.end.clone(),
                a: libm::floor(a * S_PER_MM),
                key: (face.member, face.key, face.face),
                delta,
            });
        }
        if let Some((t, n, face, contact)) = s.hit {
            let better = out.hit.as_ref().is_none_or(|h| t < h.0 || (t == h.0 && face < h.2));
            if better {
                let c: Exact = std::array::from_fn(|i| f.origin[i] + half_away(contact[i] * S_PER_MM));
                out.hit = Some((t, m.end.back_f64(n), face, mi, c, carriage_of(face)));
            }
        }
    }
    // The position bound's faces, in every contact set (§9.2, note i37): a hit on one is counted with the carry refusals.
    out.touching.extend(bound_touching);
    if let Some((t, n, face, contact)) = bound_hit
        && out.hit.as_ref().is_none_or(|h| t < h.0 || (t == h.0 && face < h.2))
    {
        out.hit = Some((t, n, face, usize::MAX, contact, false));
        ctx.bound_met.set(true);
    }
    Some(out)
}

/// The integer split of a hit (F8-9): the backoff `t' = max(0, t − 1 mm ÷ (|d| · max(|d̂ · n̂|, 10⁻³)))` and the move
/// `⌊t' · d⌋` per axis toward zero.
fn backoff(t: f64, d: [i128; 3], n: V) -> [i128; 3] {
    let dv = to_v(d);
    let len = geom::len(dv) / S_PER_MM;
    if len == 0.0 {
        return [0; 3];
    }
    let cosine = (geom::dot(dv, n) / geom::len(dv)).abs().max(1e-3);
    let t2 = (t - 1.0 / (len * cosine)).max(0.0);
    d.map(|c| (c as f64 * t2) as i128)
}

/// Run one walker's Walking tick. Returns what it counted.
pub fn step(ctx: &Ctx, w: &mut Walker) -> Counted {
    let mut counted = Counted::default();
    let k = ctx.tick;
    let part = &mut *w.part;
    let live = part.input.filter(|i| i.live(k, part.pose_epoch));
    if ctx.refused {
        counted.carry_refusal = true;
        part.reacquire = false;
        return counted;
    }
    // The latched facing applies only on its own (frame, membership); the world checked them (`facing_live`).
    let stance = part.stance as usize;
    let actor = ctx.actor;
    let dims = Dims::of(&actor.stances[if stance == 1 { uc_pack::actor::CROUCH } else { uc_pack::actor::STAND }]);
    let g = ctx.gravity;
    let f0 = w.pos;
    let mut overlap: BTreeSet<FaceKey> = BTreeSet::new();
    let reacquire = std::mem::replace(&mut part.reacquire, false);

    // 0. The law.
    let mut grounded_law = None;
    if part.grounded && g[2] < 0
        && let Some(s) = part.support
        && let Some((m, key, carriage)) = resolve(ctx, &s)
        && m.eligible(key)
        && walkable(ctx, m, key)
        && let Some(v_sup) = transport(m, carriage, f0, true)
        && within_vsup(v_sup)
    {
        grounded_law = Some((s, v_sup));
    }
    if grounded_law.is_none() {
        part.grounded = false;
        part.support = None;
    }
    let speeds = &actor.speeds_um_s[stance.min(1)];
    let modifiers = &actor.modifiers_ppm[stance.min(1)];
    let mut jumped = false;
    let mut vel: [i128; 3] = w.vel.map(i128::from);
    let mut v_sup = [0i128; 3];
    let mut support_n: Option<V> = None;
    if let Some((s, vs)) = grounded_law {
        v_sup = vs;
        let (m, key, _) = resolve(ctx, &s).expect("validated");
        let (_, n) = support_plane(m, key).expect("a support's plane");
        support_n = Some(n);
        let v_old = s.support_vel.map(i128::from);
        let mut u = sub3(vel, v_old);
        let v_des = live.map_or([0, 0], |i| input::desired(&i, part.facing, speeds, modifiers));
        let des2 = i128::from(v_des[0]).pow(2) + i128::from(v_des[1]).pow(2);
        let u2 = u[0] * u[0] + u[1] * u[1];
        let k_i = if des2 >= u2 { actor.inertia_accel_ppm } else { actor.inertia_ppm };
        for i in 0..2 {
            // The full relative velocity (at most ±110 m/s, within `i64`); the absolute limit applies when the tangent is
            // fitted (§4.3; Astra r3 of PR #107, finding 9).
            u[i] = i128::from(input::inertia_step(u[i] as i64, v_des[i], k_i));
        }
        if let Some(i) = live
            && i.jump_seq != part.jump_seq
        {
            part.jump_seq = i.jump_seq;
            let v_j = input::jump_impulse(g[2], actor.jump_height_um);
            if actor.use_jump && v_j > 0 {
                jumped = true;
                let t = fit([u[0], u[1]], n, v_sup);
                vel = [t[0], t[1], t[2] + i128::from(v_j)].map(|c| i128::from(sat(c)));
            }
        }
        if !jumped {
            vel = fit([u[0], u[1]], n, v_sup);
        }
    } else {
        if let Some(i) = live
            && i.jump_seq != part.jump_seq
        {
            part.jump_seq = i.jump_seq;
        }
        vel = std::array::from_fn(|i| i128::from(sat(vel[i] + i128::from(g[i]))));
    }

    // 3. The move: the transport first, then Phase A.
    let mut feet = f0;
    let mut v_t = [0i128; 3];
    if let Some((s, _)) = grounded_law
        && v_sup != [0; 3]
    {
        let (m, _, carriage) = resolve(ctx, &s).expect("validated");
        let geo = Geo::Transport { rigid: m.index, carriage };
        let Some(c) = cast(ctx, &dims, feet, v_sup, geo, &overlap) else {
            counted.carry_refusal = true;
            return counted;
        };
        for (p, _) in &c.penetrated {
            overlap.insert(*p);
            counted.overlap = true;
        }
        match c.hit {
            None => feet = add3(feet, v_sup),
            Some((t, n, ..)) => {
                feet = add3(feet, backoff(t, v_sup, n));
                counted.blocked = true;
            }
        }
        v_t = sub3(feet, f0);
    }
    let reference = feet;
    let own_carriage = grounded_law.and_then(|(s, _)| {
        let (m, _, c) = resolve(ctx, &s)?;
        c.map(|l| (m.index, l))
    });
    let geo_a = Geo::PhaseA { own: own_carriage };
    // Phase A's start classification always runs (findings r12-6, r27-1), even for a walker that does not move: a clip
    // that ended between ticks, a carriage that reached the walker, a restore or a `Place` are counted here.
    let Some(start) = cast(ctx, &dims, feet, [0; 3], geo_a, &overlap) else {
        counted.carry_refusal = true;
        return counted;
    };
    for (p, _) in &start.penetrated {
        if overlap.insert(*p) {
            counted.overlap = true;
        }
    }
    let plane = if grounded_law.is_some() && !jumped { support_n } else { None };
    // Phase A's own variable starts support-relative, `vel − v_sup`, and leaves recomposed with the transport achieved,
    // `u + v_T` (§4.5 step 4, finding r28-1; Astra r3 of PR #107, finding 2: a carry stopped short is not inherited whole).
    let mut u = sub3(vel, v_sup);
    let mut d = if grounded_law.is_some() { sub3(vel, v_sup) } else { vel };
    let mut stepped: Option<(Exact, Support, [i128; 3])> = None;
    let mut first_hit = true;
    // Every clear pose of the tick, in order: the commit check's fallbacks (§4.5).
    let mut clear = vec![feet];
    for _ in 0..4 {
        if d == [0; 3] {
            break;
        }
        let Some(c) = cast(ctx, &dims, feet, d, geo_a, &overlap) else {
            counted.carry_refusal = true;
            return counted;
        };
        for (p, _) in &c.penetrated {
            if overlap.insert(*p) {
                counted.overlap = true;
            }
        }
        let Some((t, n, face, mi, contact, _)) = c.hit else {
            feet = add3(feet, d);
            break;
        };
        let m_move = backoff(t, d, n);
        let fb = add3(feet, m_move);
        // The step-up (§4.3): the first hit under the grounded law on a member at rest relative to the support (Astra r3 of
        // PR #107, finding 12: a moving end cap is never stepped onto, nor does it use up the attempt), not on a takeoff
        // tick, on a possible step.
        // A bound face is no step and never at rest relative to a support (note i37).
        let at_rest = face.member != BOUND_MEMBER && grounded_law.is_some_and(|(s, _)| at_rest_relative(ctx, &s, mi, face, contact));
        if first_hit
            && at_rest
            && !jumped
            && let Some((s, _)) = grounded_law
            && let Some(done) = step_up(ctx, &dims, &s, fb, sub3(d, m_move), face, mi, contact, n, geo_a, &overlap)
        {
            stepped = Some(done);
            feet = done.0;
            break;
        }
        if at_rest {
            first_hit = false;
        }
        feet = fb;
        clear.push(feet);
        let x = sub3(d, m_move);
        let mut cons = c.touching.clone();
        if t > 0.0 {
            let (n_m, carry) = match ctx.members.get(mi) {
                Some(m) => (m.end.direction_f64(n), m.end.clone()),
                None => (n, Default::default()),
            };
            // A swept bound face keeps its `δ = 0` (the nearer of any pair; Astra r6 of PR #107, finding 1).
            let delta = if face.member == BOUND_MEMBER { 0.0 } else { dims.r_mm };
            cons.push(Con { n_w: n, n_m, carry, a: 0.0, key: (face.member, face.key, face.face), delta });
        }
        // The contact set frozen once for both solves, its pair allowances classified once (Astra r5 of PR #107, finding 5).
        let pairs = solve::Pairs::of(&cons);
        let (x2, stuck) = Problem::with_pairs(x, &cons, &pairs, plane, None).solve();
        let lim = i128::from(input::VEL_MAX);
        let limits: [(i128, i128); 3] = std::array::from_fn(|i| (-lim - v_t[i], lim - v_t[i]));
        let (u2, _) = Problem::with_pairs(u, &cons, &pairs, plane, Some(limits)).solve();
        u = u2;
        if stuck {
            counted.blocked = true;
        }
        d = x2;
    }
    let mut vel_out: [i128; 3] = std::array::from_fn(|i| i128::from(sat(u[i] + v_t[i])));

    // The commit check of collide and slide (§4.5): a newly penetrated non-carriage face refuses the pose.
    // A walker that did not move in Phase A, with no carriage moving this tick, is checked at the very pose and geometry
    // of Phase A's start classification, whose penetrated faces are all in the overlap set: nothing can be newly
    // penetrated, so the check is skipped (the same outcome; the cost measurement, §10 "Cost").
    let unmoved = feet == reference && ctx.members.iter().all(|m| m.carriage_start == m.carriage_end);
    if !unmoved
        && let Some(c) = cast(ctx, &dims, feet, [0; 3], Geo::End, &overlap)
    {
        let fresh: Vec<_> = c.penetrated.iter().filter(|(p, _)| !overlap.contains(p)).collect();
        if fresh.iter().any(|(_, carriage)| !carriage) {
            // Fall back to the last committed clear pose that passes the check (the previous iteration's end, else the
            // transported feet), counted as blocked.
            let passes = |p: Exact| {
                cast(ctx, &dims, p, [0; 3], Geo::End, &overlap)
                    .is_some_and(|c| c.penetrated.iter().all(|(f, carriage)| overlap.contains(f) || *carriage))
            };
            // F8-10: the velocity component toward each refusing triangle removed — each a frozen zero-allowance
            // constraint of the velocity solve, its normal from the triangle toward the refused capsule.
            let refused_at = feet;
            let mut cons: Vec<Con> = Vec::new();
            for (p, _) in fresh.iter().filter(|(_, carriage)| !carriage) {
                let m = &ctx.members[p.member as usize];
                let Some(q) = query::carry(m, dims.centre(refused_at), [0; 3], dims.h_mm, dims.r_mm) else { continue };
                let f = Frame64::of(&q);
                let tri = sweep::Tri { face: *p, v: member_tri(m, p.key, true), carriage: false };
                let (delta, a, b) = f.closest(0.0, &f.tri(&tri));
                let Some(n) = geom::normalise(geom::sub(a, b)) else { continue };
                cons.push(Con { n_w: m.end.back_f64(n), n_m: n, carry: m.end.clone(), a: 0.0, key: (p.member, p.key, p.face), delta });
            }
            if !cons.is_empty() {
                let lim = i128::from(input::VEL_MAX);
                let limits: [(i128, i128); 3] = std::array::from_fn(|i| (-lim - v_t[i], lim - v_t[i]));
                let (u2, _) = Problem::new(u, &cons, plane, Some(limits)).solve();
                vel_out = std::array::from_fn(|i| i128::from(sat(u2[i] + v_t[i])));
            }
            feet = clear.iter().rev().copied().find(|&p| p != feet && passes(p)).unwrap_or(reference);
            counted.blocked = true;
            stepped = None;
        } else if !fresh.is_empty() {
            for (p, _) in fresh {
                overlap.insert(*p);
            }
            counted.overlap = true;
        }
    }

    // 4. The ground step.
    part.grounded = false;
    part.support = None;
    if let Some((pose, s, sv)) = stepped {
        feet = pose;
        record(ctx, part, &mut vel_out, s, sv);
    } else if g[2] < 0 && (grounded_law.is_none() || !jumped) {
        let f_s = match grounded_law {
            Some((s, _)) => {
                let (m, key, _) = resolve(ctx, &s).expect("validated");
                let (t, n) = support_plane(m, key).expect("a plane");
                let zs = plane_z(&t, n, reference[0], reference[1]);
                [reference[0], reference[1], reference[2].min(libm::round(zs) as i128)]
            }
            None => f0,
        };
        let law = Law { grounded: grounded_law.map(|(s, _)| s), reacquire, f0 };
        match probe(ctx, &dims, feet, f_s, &law) {
            None => {}
            Some(cand) => {
                let target = [feet[0], feet[1], cand.z_star];
                let dz = target[2] - feet[2];
                if dz == 0 {
                    record_at(ctx, part, &mut vel_out, cand.support, feet);
                } else {
                    match cast(ctx, &dims, feet, [0, 0, dz], geo_a, &overlap) {
                        None => counted.carry_refusal = true,
                        Some(c) => match c.hit {
                            None => {
                                feet = target;
                                record_at(ctx, part, &mut vel_out, cand.support, feet);
                            }
                            Some((t, n, ..)) if dz < 0 => {
                                let stop = add3(feet, backoff(t, [0, 0, dz], n));
                                // The support at the reported hit pose (§4.6 step 4, finding r30-3): the least passing
                                // physical triangle within `r + 2δ_h` there, not only the face that won the hit's tie.
                                let promoted = obstruction_at_hit(ctx, &dims, feet, dz, t, geo_a, &overlap, &law);
                                feet = stop;
                                match promoted {
                                    Some(s) => record_at(ctx, part, &mut vel_out, s, feet),
                                    None => {
                                        counted.blocked = true;
                                        record_at(ctx, part, &mut vel_out, cand.support, feet);
                                    }
                                }
                            }
                            Some(_) => {
                                counted.blocked = true;
                                record_at(ctx, part, &mut vel_out, cand.support, feet);
                            }
                        },
                    }
                }
            }
        }
    }
    // 5. The stance (§4.7): decided from the live input after the ground step; the support re-probed.
    let want = live.map_or(part.stance, |i| i.crouch);
    if want != part.stance {
        let other = Dims::of(&actor.stances[if want == 1 { uc_pack::actor::CROUCH } else { uc_pack::actor::STAND }]);
        // §4.7: the new capsule touches no triangle of the contact set less the overlap set: every computed distance
        // above `r` (a zero-length cast; within E of `r` either way).
        let clear = stance_clear(ctx, &other, feet, &overlap);
        if clear {
            part.stance = want;
            if let Some(s) = part.support {
                let law = Law { grounded: Some(s), reacquire: false, f0: feet };
                // The recorded support among the new probe's passing candidates (§4.7; Astra r4 of PR #107, finding 5).
                if !probe_with(ctx, &other, feet, feet, &law, Some(&s)).1 {
                    part.grounded = false;
                    part.support = None;
                }
            }
        }
    }
    // The bound's faces hold the feet within it (§9.2, note i37).
    debug_assert!(feet.iter().all(|p| p.abs() <= i128::from(super::POSITION_MAX_MM) * PER_MM), "the feet within the bound");
    counted.carry_refusal |= ctx.bound_met.get();
    w.pos = feet;
    w.vel = vel_out.map(sat);
    counted
}

/// F8-20 and the fit (finding r24-4): `(u_x, u_y, ρ(u)) + v_sup`, the support-relative horizontal velocity reduced when
/// an axis exceeds the limit.
fn fit(u: [i128; 2], n: V, v_sup: [i128; 3]) -> [i128; 3] {
    let rho = |u: [i128; 2]| -> i128 { libm::ceil(-(n[0] * u[0] as f64 + n[1] * u[1] as f64) / n[2]) as i128 };
    let lim = i128::from(input::VEL_MAX);
    let form = |u: [i128; 2]| [u[0] + v_sup[0], u[1] + v_sup[1], rho(u) + v_sup[2]];
    let fits = |t: [i128; 3]| t.iter().all(|c| c.abs() <= lim);
    let t = form(u);
    if fits(t) {
        return t;
    }
    let c = [u[0], u[1], rho(u)];
    // φ = min over exceeding axes of (lim − sgn(c_k) v_sup_k) ÷ |c_k|, exact rational, then the four neighbours.
    let mut best: Option<(i128, i128)> = None;
    for i in 0..3 {
        if t[i].abs() > lim && c[i] != 0 {
            let num = lim - c[i].signum() * v_sup[i];
            let den = c[i].abs();
            if best.is_none_or(|(bn, bd)| num * bd < bn * den) {
                best = Some((num, den));
            }
        }
    }
    let Some((num, den)) = best else { return t.map(|c| c.clamp(-lim, lim)) };
    // The exact scaled point `a = φ u` (numerators over `den`), its four floor/ceiling neighbours ranked by distance
    // (ties x before y, floor before ceiling), the first whose tangent fits.
    let a = [u[0] * num, u[1] * num];
    let fl = a.map(|v| v.div_euclid(den));
    // Ceilings that equal the floors when exact (Astra r3 of PR #107, finding 11).
    let ce = [0, 1].map(|k| fl[k] + i128::from(a[k].rem_euclid(den) != 0));
    let mut cands: Vec<(i128, usize, [i128; 2])> = Vec::new();
    for (rank, (cx, cy)) in [(0, 0), (0, 1), (1, 0), (1, 1)].into_iter().enumerate() {
        let p = [if cx == 1 { ce[0] } else { fl[0] }, if cy == 1 { ce[1] } else { fl[1] }];
        if cands.iter().any(|c| c.2 == p) {
            continue;
        }
        let (ex, ey) = (p[0] * den - a[0], p[1] * den - a[1]);
        cands.push((ex * ex + ey * ey, rank, p));
    }
    cands.sort_by(|x, y| x.0.cmp(&y.0).then(x.1.cmp(&y.1)));
    for (_, _, p) in cands {
        let t = form(p);
        if fits(t) {
            return t;
        }
    }
    // Two axes binding together: a 5 v-unit margin, truncated toward zero.
    let num = num - 5;
    let p = [u[0] * num / den, u[1] * num / den];
    form(p).map(|c| c.clamp(-lim, lim))
}

/// The law the ground step runs under.
struct Law {
    grounded: Option<Support>,
    reacquire: bool,
    f0: Exact,
}

/// A ground candidate: its support (with its transport of the committed feet set at recording) and the feet's height.
#[derive(Clone, Copy, Debug)]
struct Candidate {
    support: Support,
    z_star: i128,
}

/// Record a support at the committed feet (§4.6 "Recording a support, on every path"): only within `V_sup`.
fn record_at(ctx: &Ctx, part: &mut WalkerPart, vel: &mut [i128; 3], s: Support, feet: Exact) {
    let Some((m, _, carriage)) = resolve(ctx, &s) else { return };
    let Some(t) = transport(m, carriage, feet, false) else { return };
    record(ctx, part, vel, s, t);
}

fn record(ctx: &Ctx, part: &mut WalkerPart, vel: &mut [i128; 3], mut s: Support, t: [i128; 3]) {
    if !within_vsup(t) {
        return;
    }
    let Some((m, key, _)) = resolve(ctx, &s) else { return };
    let Some((_, n)) = support_plane(m, key) else { return };
    s.support_vel = t.map(|c| c as i64);
    part.grounded = true;
    part.support = Some(s);
    let u = [vel[0] - t[0], vel[1] - t[1]];
    *vel = fit(u, n, t);
}

/// One probe contact: its time, face, member index and walker-frame contact point (s-units).
pub(super) type Contact = (f64, FaceKey, usize, Exact);
/// The probe's multi-hit query (§4.6 steps 1–2): the probe sphere swept straight down at `xy` from feet height `top` to
/// `bottom`, every eligible triangle's own earliest contact (start contacts kept) with its member and walker-frame contact
/// point, sorted by time then key, and grouped by anchor (within 10⁻⁶ in time and 1 µm in contact of the group's first).
pub(super) fn probe_groups(ctx: &Ctx, dims: &Dims, xy: [i128; 2], top: i128, bottom: i128) -> Option<(Vec<Contact>, Vec<Vec<usize>>)> {
    let r_g = (dims.r_g_mm * S_PER_MM) as i128;
    let centre = [xy[0], xy[1], top + r_g];
    let d = [0, 0, -(top - bottom)];
    // Every eligible triangle's own earliest contact.
    let mut contacts: Vec<(f64, FaceKey, usize, Exact)> = Vec::new();
    for (mi, m) in ctx.members.iter().enumerate() {
        if !query::local(m, centre, d, dims.r_g_mm) {
            continue;
        }
        let q = query::carry(m, centre, d, 0.0, dims.r_g_mm)?;
        let hull = query::hull_active_in(m, &q, &ctx.memo);
        let tris = query::gather(m, &q, Geo::End, &BTreeSet::new(), hull);
        let f = Frame64::of(&q);
        let back = m.end.inverse();
        for t in &tris {
            let v = f.tri(t);
            // A triangle out of the probe's reach over the whole sweep has neither a start contact nor a hit.
            if f.far(&v, dims.r_g_mm + 2.0 * sweep::DELTA_H, true) {
                continue;
            }
            let (delta, _, cp) = f.closest(0.0, &v);
            let hit = if delta <= dims.r_g_mm + 2.0 * sweep::DELTA_H {
                Some((0.0, cp))
            } else {
                sweep::sweep(&f, &v).map(|h| (h.t, h.contact))
            };
            if let Some((t_hit, c)) = hit {
                let cm: Exact = std::array::from_fn(|i| f.origin[i] + half_away(c[i] * S_PER_MM));
                let cw = back.point(cm)?;
                contacts.push((t_hit, t.face, mi, cw));
            }
        }
    }
    contacts.sort_by(|a, b| a.0.total_cmp(&b.0).then(a.1.cmp(&b.1)));
    let mut groups: Vec<Vec<usize>> = Vec::new();
    let mut anchor: Option<usize> = None;
    for i in 0..contacts.len() {
        let joins = anchor.is_some_and(|a| {
            let (ta, _, _, ca) = contacts[a];
            let (ti, _, _, ci) = contacts[i];
            (ti - ta).abs() <= 1e-6 && geom::len(to_v(sub3(ci, ca))) <= PER_UM as f64
        });
        if joins {
            groups.last_mut().expect("a group").push(i);
        } else {
            anchor = Some(i);
            groups.push(vec![i]);
        }
    }
    Some((contacts, groups))
}

/// The ground probe (§4.6 steps 1–3): one multi-hit query of the probe sphere straight down at `f₁`, start contacts
/// kept, contacts sorted and grouped by anchor, the first candidate group's least passing triangle.
fn probe(ctx: &Ctx, dims: &Dims, f1: Exact, f_s: Exact, law: &Law) -> Option<Candidate> {
    probe_with(ctx, dims, f1, f_s, law, None).0
}

/// [`probe`], and whether the triangle of `find` is among its passing candidates in any group (§4.7's stance re-probe:
/// membership, not the winner; Astra r4 of PR #107, finding 5). With `find` every group is scanned.
fn probe_with(ctx: &Ctx, dims: &Dims, f1: Exact, f_s: Exact, law: &Law, find: Option<&Support>) -> (Option<Candidate>, bool) {
    let same = |a: &Support, b: &Support| (a.section_kind, a.owner, a.object, a.endpoint, a.triangle) == (b.section_kind, b.owner, b.object, b.endpoint, b.triangle);
    let mut first: Option<Candidate> = None;
    let mut found = false;
    let top = f_s[2].max(f1[2]) + dims.g + PER_MM;
    // The grounded span, also for a reacquisition after a relocation (§4.6; review of PR #107, Kimi finding 3).
    let bottom = if law.grounded.is_some() || law.reacquire { f1[2] - dims.g } else { f1[2] };
    let Some((contacts, groups)) = probe_groups(ctx, dims, [f1[0], f1[1]], top, bottom) else { return (None, false) };
    let support_s = law.grounded.and_then(|s| {
        let (m, key, _) = resolve(ctx, &s)?;
        support_plane(m, key)
    });
    for group in groups {
        let mut best: Option<(FaceKey, Candidate)> = None;
        for &i in &group {
            let (_, face, mi, c) = contacts[i];
            let m = &ctx.members[mi];
            if face.face != 1 || !walkable(ctx, m, face.key) {
                continue;
            }
            let s = Support {
                section_kind: m.section_kind,
                owner: m.owner,
                generation: m.generation,
                object: face.key.object,
                endpoint: u32::from(face.key.endpoint),
                triangle: face.key.triangle,
                support_vel: [0; 3],
            };
            let Some((tw, n)) = support_plane(m, face.key) else { continue };
            let z_p = half_away(plane_z(&tw, n, f1[0], f1[1]));
            let z_star = bottom.max(c[2].min(z_p));
            let carriage = m.carriage(face.key.object);
            let Some(tr) = transport(m, carriage, [f1[0], f1[1], z_star], false) else { continue };
            if !within_vsup(tr) {
                continue;
            }
            let pass = match (&law.grounded, &support_s) {
                (Some(_), Some((st, sn))) => {
                    coplanar(&tw, n, st, *sn) || (c[2] as f64 - z_s(st, *sn, c)) <= dims.g_s as f64
                }
                _ => {
                    crossed(ctx, m, face.key, law.f0, f1, dims)
                        || (law.reacquire && c[2] >= f1[2] - dims.g && c[2] - law.f0[2] <= dims.g_s)
                }
            };
            if pass && find.is_some_and(|f| same(f, &s)) {
                found = true;
            }
            if pass && best.as_ref().is_none_or(|(k, _)| face < *k) {
                best = Some((face, Candidate { support: s, z_star }));
            }
        }
        if first.is_none()
            && let Some((_, c)) = best
        {
            first = Some(c);
            if find.is_none() {
                return (first, false);
            }
        }
        if found {
            break;
        }
    }
    (first, found)
}

/// Coplanar with the support (unit normals within 10⁻⁶, plane offsets within 1 µm).
fn coplanar(t: &[Exact; 3], n: V, s: &[Exact; 3], sn: V) -> bool {
    let close = geom::len(geom::sub(n, sn)) <= 1e-6;
    let off = geom::dot(to_v(sub3(t[0], s[0])), sn).abs();
    close && off <= PER_UM as f64
}

/// The airborne crossing test (§4.6): the plane faces up at both poses, `h₀ ≥ −τ`, `−(g + r_g) ≤ h₁ ≤ 0`, `h₁ ≤ h₀ + E`.
fn crossed(ctx: &Ctx, m: &Member, k: Key, f0: Exact, f1: Exact, dims: &Dims) -> bool {
    let _ = ctx;
    let height = |end: bool, p: Exact| -> Option<f64> {
        let carrier = if end { &m.end } else { &m.start };
        let up = carrier.up();
        let t = member_tri(m, k, end);
        let n = geom::triangle_normal_toward(triangle(m.pack, k), up)?;
        let facing = geom::dot(n, up);
        if facing <= 1e-3 {
            return None;
        }
        let pm = carrier.point(p)?;
        Some(geom::dot(to_v(sub3(pm, t[0])), n) / facing / S_PER_MM)
    };
    let (Some(h0), Some(h1)) = (height(false, f0), height(true, f1)) else { return false };
    let depth = (dims.g as f64 / S_PER_MM) + dims.r_g_mm;
    h0 >= -TAU_MM && h1 <= 0.0 && h1 >= -depth && h1 <= h0 + sweep::E
}

/// The support an obstruction met going down gives (§4.6 step 4, findings r29-3, r30-3): at the reported hit pose (the
/// adjustment `dz` from `feet` at time `t`, before the skin's backoff), every eligible physical triangle (face `1`: static
/// geometry, the support's own carriage, another carriage's end cap) within `r + 2δ_h` of the capsule, each with its own
/// closest point as the contact, passing [`obstruction_support`]'s test, the least by canonical key — so a start cap
/// tied with a carriage's end cap, or a failing face tied with a passing one, no longer hides it (review of PR #107,
/// Kimi finding 4). The airborne crossing is taken with the feet at that pose (finding 5).
#[allow(clippy::too_many_arguments)]
fn obstruction_at_hit(ctx: &Ctx, dims: &Dims, feet: Exact, dz: i128, t: f64, geo: Geo, overlap: &BTreeSet<FaceKey>, law: &Law) -> Option<Support> {
    let at_hit = [feet[0], feet[1], feet[2] + (dz as f64 * t) as i128];
    let reach = dims.r_mm + 2.0 * sweep::DELTA_H;
    let d = [0, 0, dz];
    let mut best: Option<(FaceKey, Support)> = None;
    for (mi, m) in ctx.members.iter().enumerate() {
        if !query::local(m, dims.centre(feet), d, dims.h_mm + dims.r_mm) {
            continue;
        }
        let Some(q) = query::carry(m, dims.centre(feet), d, dims.h_mm, dims.r_mm) else { continue };
        let hull = query::hull_active_in(m, &q, &ctx.memo);
        let f = Frame64::of(&q);
        for tri in query::gather(m, &q, geo, overlap, hull) {
            if tri.face.face != 1 || best.as_ref().is_some_and(|(k, _)| *k < tri.face) {
                continue;
            }
            let v = f.tri(&tri);
            if f.far(&v, reach, true) {
                continue;
            }
            let (delta, _, cp) = f.closest(t, &v);
            if delta > reach {
                continue;
            }
            let contact: Exact = std::array::from_fn(|i| f.origin[i] + half_away(cp[i] * S_PER_MM));
            if let Some(s) = obstruction_support(ctx, dims, mi, tri.face.key, contact, law, at_hit) {
                best = Some((tri.face, s));
            }
        }
    }
    best.map(|(_, s)| s)
}

/// An obstruction met going down, promoted when it is walkable and passes the ground step's own test (§4.6 step 4): under
/// the airborne law crossed by the feet at the hit pose `at_hit`.
fn obstruction_support(ctx: &Ctx, dims: &Dims, mi: usize, k: Key, contact: Exact, law: &Law, at_hit: Exact) -> Option<Support> {
    let m = &ctx.members[mi];
    if !walkable(ctx, m, k) {
        return None;
    }
    let c = m.end.inverse().point(contact)?;
    let ok = match law.grounded {
        Some(s) => {
            let (sm, sk, _) = resolve(ctx, &s)?;
            let (st, sn) = support_plane(sm, sk)?;
            let (tw, n) = support_plane(m, k)?;
            coplanar(&tw, n, &st, sn) || (c[2] as f64 - z_s(&st, sn, c)) <= dims.g_s as f64
        }
        None => crossed(ctx, m, k, law.f0, at_hit, dims),
    };
    ok.then_some(Support {
        section_kind: m.section_kind,
        owner: m.owner,
        generation: m.generation,
        object: k.object,
        endpoint: u32::from(k.endpoint),
        triangle: k.triangle,
        support_vel: [0; 3],
    })
}

/// Whether a hit (member `mi`, `face`, its member-frame `contact`) is on a member at rest relative to support `s` this tick
/// (§4.3's step-up condition): a physical triangle (face `1`; a swept prism's other faces belong to a moving carriage)
/// whose transport of the contact over the tick is exactly the support's.
fn at_rest_relative(ctx: &Ctx, s: &Support, mi: usize, face: FaceKey, contact: Exact) -> bool {
    let m = &ctx.members[mi];
    let (Some((sm, _, sc)), Some(p)) = (resolve(ctx, s), m.end.inverse().point(contact)) else { return false };
    face.face == 1 && transport(m, m.carriage(face.key.object), p, false).is_some_and(|t| transport(sm, sc, p, false) == Some(t))
}

/// §4.3's step-up: rise as far as clear up to `g_s`, advance the rest of the move's horizontal displacement, settle onto
/// the blocking edge's tread (once at the advance's end); accepted only onto that tread `T_b` with the rise at least
/// the edge's height. Returns the committed feet, the support and its transport of them.
#[allow(clippy::too_many_arguments)]
fn step_up(
    ctx: &Ctx,
    dims: &Dims,
    s: &Support,
    fb: Exact,
    rest: [i128; 3],
    face: FaceKey,
    mi: usize,
    contact: Exact,
    n_w: V,
    geo: Geo,
    overlap: &BTreeSet<FaceKey>,
) -> Option<(Exact, Support, [i128; 3])> {
    let m = &ctx.members[mi];
    // The in-plane normal must be defined (something walked into) and the contact a possible step.
    let (sm, sk, _) = resolve(ctx, s)?;
    let (st, sn) = support_plane(sm, sk)?;
    let nt = geom::sub(n_w, geom::scale(sn, geom::dot(n_w, sn)));
    if geom::len(nt) < 1e-3 || face.face != 1 {
        return None;
    }
    let c_h = m.end.inverse().point(contact)?;
    let climb = c_h[2] as f64 - z_s(&st, sn, c_h);
    if climb > dims.g_s as f64 {
        return None;
    }
    // Rise.
    let up = cast(ctx, &dims, fb, [0, 0, dims.g_s], geo, overlap)?;
    if up.penetrated.iter().any(|(p, _)| !overlap.contains(p)) {
        return None;
    }
    let rise = match up.hit {
        None => [0, 0, dims.g_s],
        // A leg the position bound stops is no step: the ordinary slide resumes from the backed-off riser hit (§4.3 step 3,
        // note i37; Astra r6 of PR #107, finding 2), as a settle the bound stops already is.
        Some((_, _, face, ..)) if face.member == BOUND_MEMBER => return None,
        Some((t, n, ..)) => backoff(t, [0, 0, dims.g_s], n),
    };
    let risen = add3(fb, rise);
    // The rise must be at least the height the edge needed (§4.3 "Accept", finding r17-3): the edge's height above the
    // capsule's lowest point, `g` above the feet — not above the feet (review r17's slab: a rise lowered by a slab
    // overhead still clears an edge the body already clears by its leg gap).
    if (risen[2] - fb[2]) as f64 + 1.0 < climb - dims.g as f64 {
        return None;
    }
    // Advance.
    let horiz = [rest[0], rest[1], 0];
    let adv = cast(ctx, &dims, risen, horiz, geo, overlap)?;
    if adv.penetrated.iter().any(|(p, _)| !overlap.contains(p)) {
        return None;
    }
    let end = match adv.hit {
        None => add3(risen, horiz),
        Some((_, _, face, ..)) if face.member == BOUND_MEMBER => return None,
        Some((t, n, ..)) => add3(risen, backoff(t, horiz, n)),
    };
    // The blocking tread `T_b` within the tread box (finding r21-6): the AABB of `c_h` enlarged by 1 mm and of the second
    // settle's probe over the advance's horizontal path.
    let r_g = (dims.r_g_mm * S_PER_MM) as i128;
    let mut lo = [risen[0].min(end[0]) - r_g, risen[1].min(end[1]) - r_g, risen[2] - dims.g - PER_MM];
    let mut hi = [risen[0].max(end[0]) + r_g, risen[1].max(end[1]) + r_g, fb[2].max(risen[2]) + dims.g + 2 * r_g + 2 * PER_MM];
    for i in 0..3 {
        lo[i] = lo[i].min(c_h[i] - PER_MM);
        hi[i] = hi[i].max(c_h[i] + PER_MM);
    }
    let tread = tread::gather(m, (lo, hi), c_h, |k| member_tri(m, k, true), |k| walkable(ctx, m, k));
    let in_tread = |c: &Candidate| {
        c.support.section_kind == m.section_kind
            && c.support.owner == m.owner
            && tread.iter().any(|t| {
                t.face.key == Key { object: c.support.object, endpoint: c.support.endpoint as u8, triangle: c.support.triangle }
            })
    };
    let law = Law { grounded: Some(*s), reacquire: false, f0: fb };
    // Settle, at most twice: at the advance's end; then, if that settles onto anything but `T_b`, where the advance
    // first enters `T_b`'s footprints (F8-21).
    let settle = |at: Exact| -> Option<Option<(Exact, Candidate)>> {
        let Some(cand) = probe(ctx, dims, at, [at[0], at[1], fb[2]], &law) else { return Some(None) };
        if !in_tread(&cand) {
            return Some(None);
        }
        let target = [at[0], at[1], cand.z_star];
        let dz = target[2] - at[2];
        if dz != 0 {
            let c = cast(ctx, &dims, at, [0, 0, dz], geo, overlap)?;
            if c.hit.is_some() || c.penetrated.iter().any(|(p, _)| !overlap.contains(p)) {
                return None;
            }
        }
        Some(Some((target, cand)))
    };
    let (settled, cand) = match settle(end)? {
        Some(done) => done,
        None => {
            let (t_e, _) = tread::first_entry([risen[0], risen[1]], [end[0] - risen[0], end[1] - risen[1]], &tread)?;
            let xy = tread::entry_point([risen[0], risen[1]], [end[0] - risen[0], end[1] - risen[1]], t_e);
            settle([xy[0], xy[1], risen[2]])??
        }
    };
    // The commit check of the settled pose.
    let check = cast(ctx, &dims, settled, [0; 3], Geo::End, overlap)?;
    if check.penetrated.iter().any(|(p, _)| !overlap.contains(p)) {
        return None;
    }
    let (cm, _, carriage) = resolve(ctx, &cand.support)?;
    let t = transport(cm, carriage, settled, false)?;
    Some((settled, cand.support, t))
}

/// §4.7's clearance of a stance at the committed feet: every triangle of the tick's end geometry (less the overlap set)
/// farther than `r` from the capsule's axis.
pub(super) fn stance_clear(ctx: &Ctx, dims: &Dims, feet: Exact, overlap: &BTreeSet<FaceKey>) -> bool {
    let centre = dims.centre(feet);
    ctx.members.iter().all(|m| {
        if !query::local(m, centre, [0; 3], dims.h_mm + dims.r_mm) {
            return true;
        }
        let Some(q) = query::carry(m, centre, [0; 3], dims.h_mm, dims.r_mm) else { return false };
        let hull = query::hull_active_in(m, &q, &ctx.memo);
        let tris = query::gather(m, &q, Geo::End, overlap, hull);
        let f = Frame64::of(&q);
        sweep::least_distance(&f, &tris).is_none_or(|(d, _)| d > dims.r_mm)
    })
}

#[cfg(test)]
mod normal_tests {
    use super::*;
    use crate::broad::Forest;
    use crate::walk::scene::{Carrier, Role};
    use uc_pack::{Layer, Object, Pack};

    /// Astra r4 of PR #107, finding 4: the support plane, and the crossing test, take the exact pack normal (carried into
    /// the walker's frame), never a binary64 cross product of lattice-unit edges. The reviewer's walkable sliver — edges
    /// `(N, N − 2, 1)` and `(N + 1, N − 1, 1)` mm, `N = 67,107,008` — has the exact normal `(−1, 1, 2) ÷ √6`, its true
    /// rise along X one half; the lattice-unit cross product gave about 0.737.
    #[test]
    fn the_support_plane_takes_the_exact_normal() {
        let n = 67_107_008i32;
        let t0 = [-n / 2, -n / 2, 0];
        let tri = [t0, [t0[0] + n, t0[1] + n - 2, 1], [t0[0] + n + 1, t0[1] + n - 1, 1]];
        let pack = Pack {
            frame: "f".into(),
            objects: vec![Object { id: "sliver".into(), layer: Layer::Deck, triangles: vec![tri], aperture: None, open_triangles: None }],
            apertures: vec![],
            poses: vec![],
            supports: vec![],
        };
        let forest = Forest::build(&pack, &[], 0);
        let m = Member {
            index: 0,
            role: Role::Own,
            section_kind: 2,
            owner: 1,
            generation: 0,
            frame: 1,
            pack: &pack,
            forest: &forest,
            interior: None,
            end: Carrier::identity(),
            start: Carrier::identity(),
            open: vec![],
            carriage_end: vec![],
            carriage_start: vec![],
        };
        let key = Key { object: 0, endpoint: 0, triangle: 0 };
        let (_, nn) = support_plane(&m, key).expect("a plane");
        let s = 6f64.sqrt();
        assert!(nn.iter().zip([-1.0 / s, 1.0 / s, 2.0 / s]).all(|(a, b)| (a - b).abs() < 1e-12), "{nn:?}");
        assert!((-nn[0] / nn[2] - 0.5).abs() < 1e-12, "the rise along X");
    }
}
