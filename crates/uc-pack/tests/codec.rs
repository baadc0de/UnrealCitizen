//! Synthetic geometry is independent of the archive and the host text conventions; the v2 container refuses what it
//! cannot read completely.
use uc_pack::{Body, Bundle, Kind, Pack};

fn platform() -> Pack {
    let source = include_str!("../fixtures/platform.json").replace("\r\n", "\n");
    serde_json::from_str(&source).unwrap()
}
fn vehicle() -> Pack {
    serde_json::from_str(&include_str!("../fixtures/vehicle.json").replace("\r\n", "\n")).unwrap()
}
/// Recompute the trailer after editing the bytes before it, so only the edit can make decoding fail.
fn resealed(mut body: Vec<u8>) -> Vec<u8> {
    let checksum = blake3::hash(&body);
    body.extend(checksum.as_bytes());
    body
}

#[test]
fn content_identity_and_codec() {
    let source = include_str!("../fixtures/platform.json").replace("\r\n", "\n");
    let crlf: Pack = serde_json::from_str(&source.replace('\n', "\r\n")).unwrap();
    let bundle = Bundle::single("platform", Body::Environment(platform()));
    let bytes = bundle.encode().unwrap();
    assert_eq!(
        bytes,
        Bundle::single("platform", Body::Environment(crlf))
            .encode()
            .unwrap()
    );
    assert_eq!(&bytes[..8], b"UCPACK\0\x02");
    let (decoded, digest) = Bundle::decode(&bytes).unwrap();
    assert_eq!(decoded, bundle);
    assert_eq!(digest.as_bytes(), &bytes[bytes.len() - 32..]);
    assert_eq!(
        digest.to_hex().as_str(),
        "54f4415bfd7ac9b4a412c90c31090cc3dd71c10cd6c27f48a946141b6f5805ef"
    );
    // Extra bytes must fail even with a newly computed, valid checksum.
    let mut extra = bytes[..bytes.len() - 32].to_vec();
    extra.push(0);
    assert!(Bundle::decode(&resealed(extra)).is_err());
    for i in [0, 7, 8, bytes.len() / 2, bytes.len() - 1] {
        let mut damaged = bytes.clone();
        damaged[i] ^= 1;
        assert!(Bundle::decode(&damaged).is_err(), "byte {i} flipped");
    }
    assert!(Bundle::decode(&bytes[..bytes.len() - 1]).is_err());
}

#[test]
fn refuses_v1_and_unknown_sections() {
    let bytes = Bundle::single("platform", Body::Environment(platform()))
        .encode()
        .unwrap();
    // A v1 file (its magic) is refused by name, whatever follows.
    let mut v1 = bytes[..bytes.len() - 32].to_vec();
    v1[7] = 1;
    let err = Bundle::decode(&resealed(v1)).unwrap_err().to_string();
    assert!(err.contains("v1"), "{err}");
    // Layout: magic (8), section count (u64), then the first section's kind (u32) and schema (u32).
    let body = &bytes[..bytes.len() - 32];
    assert_eq!(&body[16..20], &Kind::Environment.code().to_le_bytes());
    assert_eq!(&body[20..24], &Kind::Environment.schema().to_le_bytes());
    let mut kind = body.to_vec();
    kind[16..20].copy_from_slice(&99u32.to_le_bytes());
    let err = Bundle::decode(&resealed(kind)).unwrap_err().to_string();
    assert!(err.contains("unknown section kind 99"), "{err}");
    let mut schema = body.to_vec();
    schema[20..24].copy_from_slice(&2u32.to_le_bytes());
    let err = Bundle::decode(&resealed(schema)).unwrap_err().to_string();
    assert!(err.contains("schema 2"), "{err}");
    // A vehicle payload read as an environment is still a contact frame: kinds are the writer's word, so swapping
    // them changes the identity, which is why the digest covers the kind.
    let mut swapped = body.to_vec();
    swapped[16..20].copy_from_slice(&Kind::Vehicle.code().to_le_bytes());
    let (other, digest) = Bundle::decode(&resealed(swapped)).unwrap();
    assert_eq!(other.sections[0].body.kind(), Kind::Vehicle);
    assert_ne!(digest, Bundle::decode(&bytes).unwrap().1);
}

#[test]
fn sections_are_unique_and_merge_in_order() {
    let room = Bundle::single("room", Body::Environment(platform()));
    let ship = Bundle::single("ship", Body::Vehicle(vehicle()));
    let merged = Bundle::merge([ship.clone(), room.clone()]).unwrap();
    assert_eq!(merged.sections.len(), 2);
    assert_eq!(merged.sections[0].id, "ship");
    assert_eq!(merged.sections[1].id, "room");
    let (decoded, digest) = Bundle::decode(&merged.encode().unwrap()).unwrap();
    assert_eq!(decoded, merged);
    // Order is part of the identity.
    let reversed = Bundle::merge([room.clone(), ship.clone()]).unwrap();
    assert_ne!(
        Bundle::decode(&reversed.encode().unwrap()).unwrap().1,
        digest
    );
    // A section's own digest does not depend on its neighbours.
    assert_eq!(
        merged.sections[1].digest().unwrap(),
        room.sections[0].digest().unwrap()
    );
    assert_eq!(merged.contact(Kind::Vehicle).unwrap().0, "ship");
    assert_eq!(merged.contact(Kind::Environment).unwrap().0, "room");
    // The same (kind, id) twice is refused; the same id under another kind is not.
    assert!(Bundle::merge([room.clone(), room.clone()]).is_err());
    let same_id = Bundle::single("room", Body::Vehicle(vehicle()));
    let both = Bundle::merge([room.clone(), same_id]).unwrap();
    assert!(both.encode().is_ok());
    // Several sections of one kind: a contact lookup must not pick one silently.
    let two_rooms =
        Bundle::merge([room, Bundle::single("hall", Body::Environment(platform()))]).unwrap();
    assert!(two_rooms.contact(Kind::Environment).is_err());
    assert!(two_rooms.contact(Kind::Vehicle).is_err());
    // Nothing to write, or a section without an id.
    assert!(Bundle { sections: vec![] }.encode().is_err());
    assert!(
        Bundle::single("", Body::Vehicle(vehicle()))
            .encode()
            .is_err()
    );
}
