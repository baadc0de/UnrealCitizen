//! WP-F7 PR 1's witnesses (§16, compared across targets by `check_determinism.ps1`): the content resources and §3.3's
//! figures of every built-in bundle, pad quaternions at Shepperd's branch boundaries and of a general basis; and, for a
//! prepared scenario's bundle (`uc-bot --content-resources RECORD [BUNDLE]`, `check_determinism.ps1 -Landing`), the
//! route's pads, frame apertures, environment boxes, clusters, `S`, the depth margins, every static carry charge and
//! each body's boundary round trip. Nothing is pinned here: the rules' tests pin the values; these lines must be equal
//! on both targets.
use uc_rules::Content;

/// The lines of one content's landing resources and figures, each prefixed by `tag`.
pub fn lines(tag: &str, c: &Content) -> Vec<String> {
    let l = c.landing();
    let mut out = Vec::new();
    for p in &l.pads {
        let rule = p.rule.map_or("unusable".to_string(), |r| format!("q={:?} up={:?} dims={:?}", r.orientation.0, r.up_ppm, r.dimensions_mm));
        out.push(format!("{tag} pad {:016x} frame={} env={} {} {rule}", p.id, p.frame, p.environment, p.name));
    }
    let mut h = blake3::Hasher::new();
    for a in &l.apertures {
        h.update(format!("{:016x} {} {} {};", a.id, a.frame, a.environment, a.name).as_bytes());
    }
    out.push(format!("{tag} apertures {} digest={}", l.apertures.len(), h.finalize().to_hex()));
    let a = &l.admitted;
    out.push(format!("{tag} boxes {:?}", a.boxes));
    out.push(format!("{tag} clusters {:?}", a.clusters));
    out.push(format!(
        "{tag} figures r_max={} b_max={} s={} w={}",
        a.ships.r_max_mm,
        a.ships.b_max_mm,
        a.ships.s_base_mm(),
        a.ships.w_mm()
    ));
    for d in &a.depth {
        out.push(format!("{tag} depth body={} inner_mm={:?} outer={:?}", d.body, d.inner_mm, d.outer_mm));
    }
    let pairs = uc_rules::landing::admission::all_charges(c.bundle(), c.frames()).expect("an admitted bundle");
    for ch in &pairs {
        out.push(format!("{tag} s_w from={} env_frame={} s_units={}", ch.from, ch.environment_frame, ch.s_units));
    }
    for r in &a.round_trips {
        out.push(format!("{tag} round_trip body={} from={} epsilon={}", r.body, r.worst_ancestor, r.epsilon));
    }
    out
}

/// The default run's lines: the built-in bundles, then the pad quaternions of §16's synthetic bases.
pub fn witness() -> Vec<String> {
    let mut out = Vec::new();
    for (name, c) in [
        ("toy", ucsim::toy::content()),
        ("world", ucsim::toy::world_content()),
        ("route", ucsim::toy::route_content()),
        ("walk", ucsim::toy::walk_content()),
    ] {
        out.extend(lines(&format!("landing {name}"), &c));
    }
    let q = |c: [f64; 4]| -> [[i32; 3]; 3] {
        let [x, y, z, w] = c;
        let m = [
            [1.0 - 2.0 * (y * y + z * z), 2.0 * (x * y - w * z), 2.0 * (x * z + w * y)],
            [2.0 * (x * y + w * z), 1.0 - 2.0 * (x * x + z * z), 2.0 * (y * z - w * x)],
            [2.0 * (x * z - w * y), 2.0 * (y * z + w * x), 1.0 - 2.0 * (x * x + y * y)],
        ];
        std::array::from_fn(|c| std::array::from_fn(|r| libm::round(m[r][c] * 1e6) as i32))
    };
    let half = core::f64::consts::FRAC_1_SQRT_2;
    let yaw = 170f64.to_radians();
    let bases: [(&str, [[i32; 3]; 3]); 9] = [
        ("identity", q([0.0, 0.0, 0.0, 1.0])),
        ("x-half", q([1.0, 0.0, 0.0, 0.0])),
        ("y-half", q([0.0, 1.0, 0.0, 0.0])),
        ("z-half", q([0.0, 0.0, 1.0, 0.0])),
        ("x-quarter", q([half, 0.0, 0.0, half])),
        ("y-quarter", q([0.0, half, 0.0, half])),
        ("xy-half", q([half, half, 0.0, 0.0])),
        ("yaw-170", q([0.0, 0.0, libm::sin(yaw / 2.0), libm::cos(yaw / 2.0)])),
        ("general", q([0.43397915, -0.17366207, -0.61993325, 0.63022727])),
    ];
    for (name, a) in bases {
        let p = uc_rules::landing::resources::pad_quaternion(&a).expect("a rotation");
        out.push(format!("landing shepperd {name} basis={a:?} q={:?} up={:?}", p.0, uc_rules::landing::resources::up_ppm(p)));
    }
    out
}

/// `uc-bot --content-resources RECORD [BUNDLE]`: a prepared scenario's bundle (the one its record names, or a copy whose
/// digest is the record's) admitted, and its lines.
pub fn route(record: &str, bundle: Option<&str>) -> Result<Vec<String>, String> {
    let text = std::fs::read_to_string(record).map_err(|e| format!("{record}: {e}"))?;
    let r: serde_json::Value = serde_json::from_str(&text).map_err(|e| format!("{record}: {e}"))?;
    let recorded = r["bundle"]["digest"].as_str().ok_or("the record has no bundle digest")?;
    let path = match bundle {
        Some(b) => std::path::PathBuf::from(b),
        None => {
            let full = std::fs::canonicalize(record).map_err(|e| format!("{record}: {e}"))?;
            let root = full.parent().and_then(|p| p.parent()).ok_or("the record's content root")?;
            root.join(r["bundle"]["pack"].as_str().ok_or("the record names no bundle pack")?)
        }
    };
    let bytes = std::fs::read(&path).map_err(|e| format!("{}: {e}", path.display()))?;
    let (b, digest) = uc_pack::Bundle::decode(&bytes).map_err(|e| format!("{e:#}"))?;
    if digest.to_hex().as_str() != recorded {
        return Err(format!("{}: bundle digest {digest} is not the record's ({recorded})", path.display()));
    }
    let c = Content::new(b, *digest.as_bytes(), &uc_rules::Requirements::rules())?;
    let mut out = vec![format!("landing bundle {digest}")];
    out.extend(lines("landing route", &c));
    Ok(out)
}
