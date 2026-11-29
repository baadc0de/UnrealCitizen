//! Synthetic geometry is independent of the archive and the host text conventions.
use uc_pack::Pack;
#[test]
fn content_identity_and_codec() {
    let source = include_str!("../fixtures/platform.json").replace("\r\n", "\n");
    let pack: Pack = serde_json::from_str(&source).unwrap();
    let crlf: Pack = serde_json::from_str(&source.replace('\n', "\r\n")).unwrap();
    let bytes = pack.encode().unwrap();
    assert_eq!(bytes, crlf.encode().unwrap());
    let (decoded, digest) = Pack::decode(&bytes).unwrap();
    assert_eq!(decoded, pack);
    assert_eq!(
        digest.to_hex().as_str(),
        "d5960283517aee15f283fd3531c5db535e34f266d2bba5e3771bb6bc789538da"
    );
    // Extra bytes must fail even with a newly computed, valid checksum.
    let mut extra = bytes[..bytes.len() - 32].to_vec();
    extra.push(0);
    let checksum = blake3::hash(&extra);
    extra.extend(checksum.as_bytes());
    assert!(Pack::decode(&extra).is_err());
    for i in [0, 8, bytes.len() - 1] {
        let mut damaged = bytes.clone();
        damaged[i] ^= 1;
        assert!(Pack::decode(&damaged).is_err());
    }
    assert!(Pack::decode(&bytes[..bytes.len() - 1]).is_err());
}
