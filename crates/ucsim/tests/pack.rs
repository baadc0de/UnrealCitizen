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
    let bytes = pack.encode().unwrap();
    let mut config = UcConfig::toy();
    let mut handle = std::ptr::null_mut();
    let create = |cfg: &UcConfig, out: &mut *mut UcSession| unsafe {
        uc_create_with_pack(cfg, bytes.as_ptr(), bytes.len() as u32, out)
    };
    assert_eq!(create(&config, &mut handle), UC_INCOMPATIBLE);
    assert!(handle.is_null());
    config.pack_digest = *uc_pack::Pack::decode(&bytes).unwrap().1.as_bytes();
    assert_eq!(create(&config, &mut handle), UC_OK);
    assert_eq!(
        unsafe { (&*handle).simulation_pack().unwrap().frame.as_str() },
        "synthetic"
    );
    assert_eq!(unsafe { uc_stop(handle) }, UC_OK);
    assert_eq!(unsafe { uc_destroy(handle) }, UC_OK);
}
