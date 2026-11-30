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
    let bytes = uc_pack::Bundle::single("synthetic", uc_pack::Body::Environment(pack))
        .encode()
        .unwrap();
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
