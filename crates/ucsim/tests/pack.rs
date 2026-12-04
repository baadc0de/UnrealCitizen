//! Installed content must match the negotiated config before a session can start.
use ucsim::*;
#[test]
fn packed_session_checks_bytes_and_configuration() {
    let pack = uc_pack::Pack {
        frame: "synthetic".into(),
        objects: vec![],
        apertures: vec![],
        poses: vec![],
        supports: vec![],
    };
    // WP-F8 PR 1: an environment needs its interior section.
    let bytes = uc_pack::Bundle {
        sections: vec![
            uc_pack::Section::new("synthetic", uc_pack::Body::Environment(pack.clone())),
            uc_pack::Section::new(
                "synthetic",
                uc_pack::Body::Interior(uc_pack::Interior::inert(uc_pack::interior::Owner::Environment, 0)),
            ),
        ],
    }
    .encode()
    .unwrap();
    let without = uc_pack::Bundle::single("synthetic", uc_pack::Body::Environment(pack)).encode().unwrap();
    let mut without_config = UcConfig::toy();
    without_config.pack_digest = *uc_pack::Bundle::decode(&without).unwrap().1.as_bytes();
    let mut handle = std::ptr::null_mut();
    assert_eq!(
        unsafe { uc_create_with_pack(&without_config, without.as_ptr(), without.len() as u32, &mut handle) },
        UC_INCOMPATIBLE,
        "an environment without its interior"
    );
    assert!(handle.is_null());
    let mut config = UcConfig::toy();
    let mut handle = std::ptr::null_mut();
    let create = |cfg: &UcConfig, bytes: &[u8], out: &mut *mut UcSession| unsafe {
        uc_create_with_pack(cfg, bytes.as_ptr(), bytes.len() as u32, out)
    };
    assert_eq!(create(&config, &bytes, &mut handle), UC_INCOMPATIBLE);
    assert!(handle.is_null());
    config.pack_digest = *uc_pack::Bundle::decode(&bytes).unwrap().1.as_bytes();
    // A v1 file is refused even under its own digest: the container is part of the content identity.
    let mut v1 = bytes[..bytes.len() - 32].to_vec();
    v1[7] = 1;
    let v1_digest = blake3::hash(&v1);
    v1.extend(v1_digest.as_bytes());
    let mut v1_config = config;
    v1_config.pack_digest = *v1_digest.as_bytes();
    assert_eq!(create(&v1_config, &v1, &mut handle), UC_INCOMPATIBLE);
    assert!(handle.is_null());
    assert_eq!(create(&config, &bytes, &mut handle), UC_OK);
    let installed = unsafe { (&*handle).simulation_pack().unwrap() };
    let (id, frame) = installed.contact(uc_pack::Kind::Environment).unwrap();
    assert_eq!((id, frame.frame.as_str()), ("synthetic", "synthetic"));
    assert_eq!(unsafe { uc_stop(handle) }, UC_OK);
    assert_eq!(unsafe { uc_destroy(handle) }, UC_OK);
}

/// WP-F6 §3 (F0's planned test): an older pack, a ship with kind 3 (flight) only, is refused at session creation with
/// `UC_INCOMPATIBLE` under the ruleset that requires a quantum section of every ship; the same ship with its quantum
/// section is admitted under its own digest. WP-F8 PR 1: likewise a ship without its `interior` section.
#[test]
fn a_ship_without_its_quantum_section_is_incompatible() {
    let empty = uc_pack::Pack { frame: "ship".into(), objects: vec![], apertures: vec![], poses: vec![], supports: vec![] };
    let flight: uc_pack::Flight = serde_json::from_str(include_str!("../../uc-pack/fixtures/flight.json")).unwrap();
    let quantum: uc_pack::Quantum = serde_json::from_str(include_str!("../../uc-pack/fixtures/quantum.json")).unwrap();
    let mut sections = vec![
        uc_pack::Section::new("ship", uc_pack::Body::Vehicle(empty)),
        uc_pack::Section::new("ship", uc_pack::Body::Flight(flight)),
    ];
    let create = |sections: &[uc_pack::Section]| {
        let bytes = uc_pack::Bundle { sections: sections.to_vec() }.encode().unwrap();
        let mut config = UcConfig::toy();
        config.pack_digest = *uc_pack::Bundle::decode(&bytes).unwrap().1.as_bytes();
        let mut handle = std::ptr::null_mut();
        let code = unsafe { uc_create_with_pack(&config, bytes.as_ptr(), bytes.len() as u32, &mut handle) };
        if !handle.is_null() {
            unsafe {
                assert_eq!(uc_stop(handle), UC_OK);
                assert_eq!(uc_destroy(handle), UC_OK);
            }
        }
        (code, handle.is_null())
    };
    assert_eq!(create(&sections), (UC_INCOMPATIBLE, true));
    sections.push(uc_pack::Section::new("ship", uc_pack::Body::Quantum(quantum)));
    assert_eq!(create(&sections), (UC_INCOMPATIBLE, true), "no interior section");
    sections.push(uc_pack::Section::new(
        "ship",
        uc_pack::Body::Interior(uc_pack::Interior::inert(uc_pack::interior::Owner::Vehicle, 0)),
    ));
    // WP-F7 §17 PR 1 (i): a ship without its `landing` section (a pack of kinds 1, 3, 6 and 8) is incompatible too.
    assert_eq!(create(&sections), (UC_INCOMPATIBLE, true), "no landing section");
    sections.push(uc_pack::Section::new("ship", uc_pack::Body::Landing(uc_pack::Landing::none())));
    assert_eq!(create(&sections), (UC_OK, false));
}
