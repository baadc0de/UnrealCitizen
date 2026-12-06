//! WP-F9 §4 and §9 ("Handles", "Exact rows", "Retirement", "Strict attachment"): incarnation handles in the rules'
//! registrar state, without a session. Each test attaches its actors itself.
use uc_rules::grants::*;

fn request(actor: u64, id: u64, target: Resource, epoch: u64, action: Action) -> Request {
    Request { actor, id, target, epoch, action }
}
fn seat(index: u32, pilot: bool) -> Row {
    Row { kind: ShipKind::Seat, index, pilot }
}
fn door(index: u32) -> Row {
    Row { kind: ShipKind::Door, index, pilot: false }
}
fn grants() -> Grants {
    let mut g = Grants::new([]).unwrap();
    g.advance(1);
    g
}

/// Allocation from 1; with the last handle forced to 2⁴⁰ − 2 the next two registrations get 2⁴⁰ − 1 and `Full`; never
/// reissued across retire, detach and re-attach; ids round-trip and are disjoint from every legacy kind.
#[test]
fn handles_count_from_one_to_two_to_the_forty_minus_one_and_are_never_reissued() {
    let mut g = grants();
    g.attach(1, true).unwrap();
    assert_eq!(g.register(1, 9, 1, &[]), Ok(1));
    assert_eq!(g.register(1, 9, 2, &[]), Ok(2));
    assert_eq!(g.retire(1, 9, 1, false), Ok(Some(1)));
    g.detach(1);
    g.attach(1, true).unwrap();
    assert_eq!(g.register(1, 9, 1, &[]), Ok(3), "never reissued across retire, detach and re-attach");
    g.force_last_handle(HANDLE_MAX - 1);
    assert_eq!(g.register(1, 10, 1, &[]), Ok(HANDLE_MAX));
    assert_eq!(g.register(1, 11, 1, &[]), Err(Refusal::Full));
    // Ids: a bijection in a namespace of its own.
    for (h, index) in [(1, 0), (1, INDEX_LIMIT - 1), (HANDLE_MAX, 0), (HANDLE_MAX, INDEX_LIMIT - 1), (77, 5)] {
        let id = ship_resource(h, index);
        assert_eq!(Resource::ShipSeat(id).ship_row(), Some((h, ShipKind::Seat, index)));
        assert_eq!(Resource::ShipDoor(id).ship_row(), Some((h, ShipKind::Door, index)));
        assert_eq!(Resource::ShipLift(id).ship_row(), Some((h, ShipKind::Lift, index)));
        for legacy in [Resource::Seat(id), Resource::Door(id), Resource::Lift(id), Resource::Pad(id), Resource::FlightControl(id)] {
            assert_eq!(legacy.ship_row(), None);
            assert_ne!(legacy, Resource::ShipSeat(id));
        }
    }
    assert_eq!(ship_resource(HANDLE_MAX, INDEX_LIMIT - 1), u64::MAX, "the namespace fills u64 exactly");
}

/// Zero rows valid; 256 accepted, 257 `Invalid`; a repeated `(kind, index)` `Invalid`; an index of 2²⁴ `Invalid`; a
/// pilot door `Invalid`; the handle and row caps `Full`; one registration per incarnation; legacy attachments refused.
#[test]
fn registration_shapes_and_capacities() {
    let mut g = grants();
    g.attach(1, true).unwrap();
    g.attach(2, false).unwrap();
    assert_eq!(g.register(2, 9, 1, &[]), Err(Refusal::Invalid), "a legacy attachment registers nothing");
    assert_eq!(g.register(3, 9, 1, &[]), Err(Refusal::Invalid), "nor an unattached actor");
    let rows: Vec<Row> = (0..257).map(door).collect();
    assert_eq!(g.register(1, 9, 1, &rows), Err(Refusal::Invalid));
    assert_eq!(g.register(1, 9, 1, &[door(3), door(3)]), Err(Refusal::Invalid));
    assert_eq!(g.register(1, 9, 1, &[door(INDEX_LIMIT)]), Err(Refusal::Invalid));
    assert_eq!(g.register(1, 9, 1, &[Row { pilot: true, ..door(1) }]), Err(Refusal::Invalid));
    assert_eq!(g.incarnation_counts(), IncarnationCounts::default(), "a refusal changes nothing");
    assert!(g.register(1, 9, 1, &rows[..256]).is_ok());
    assert_eq!(g.register(1, 9, 1, &[]), Err(Refusal::Invalid), "one registration per incarnation");
    assert!(g.register(1, 9, 2, &[]).is_ok(), "zero rows");
    // The row cap: 256 rows a registration up to 65,536, then Full.
    let mut ship = 100;
    while g.incarnation_counts().rows + 256 <= ROWS_MAX {
        ship += 1;
        g.register(1, ship, 1, &rows[..256]).unwrap();
    }
    assert_eq!(g.incarnation_counts().rows, ROWS_MAX);
    assert_eq!(g.register(1, 5, 1, &[door(0)]), Err(Refusal::Full));
    assert!(g.register(1, 5, 1, &[]).is_ok(), "zero rows still fit");
    // The handle cap.
    while g.incarnation_counts().handles < HANDLES_MAX {
        ship += 1;
        g.register(1, ship, 1, &[]).unwrap();
    }
    assert_eq!(g.register(1, 1, 1, &[]), Err(Refusal::Full));
}

/// §9 "Exact rows" (finding 8): on a zero-row registration, a door claim and a door write naming `(h << 24) | 7` are
/// denied; on a ship registered with a seat at index 3 only, a ship door claim and write on index 3 are denied; the
/// lease rows and F9's accounting unchanged. A foreign handle is denied too.
#[test]
fn only_the_exact_registered_rows_exist() {
    let mut g = grants();
    g.attach(1, true).unwrap();
    g.attach(2, true).unwrap();
    let empty = g.register(1, 9, 1, &[]).unwrap();
    let seated = g.register(1, 10, 1, &[seat(3, false)]).unwrap();
    let before = g.incarnation_counts();
    let mut id = 0;
    let mut deny = |g: &mut Grants, actor, target, action| {
        id += 1;
        assert!(!g.decide(request(actor, id, target, 0, action)).granted, "{target:?} {action:?}");
    };
    deny(&mut g, 1, Resource::ShipDoor(ship_resource(empty, 7)), Action::Claim);
    deny(&mut g, 1, Resource::ShipDoor(ship_resource(empty, 7)), Action::Set(1));
    deny(&mut g, 1, Resource::ShipDoor(ship_resource(seated, 3)), Action::Claim);
    deny(&mut g, 1, Resource::ShipDoor(ship_resource(seated, 3)), Action::Set(1));
    deny(&mut g, 1, Resource::ShipLift(ship_resource(seated, 3)), Action::Claim);
    deny(&mut g, 2, Resource::ShipSeat(ship_resource(seated, 3)), Action::Claim);
    deny(&mut g, 1, Resource::ShipFlight(seated), Action::Claim);
    assert_eq!(g.incarnation_counts(), before);
    assert!(g.decide(request(1, 99, Resource::ShipSeat(ship_resource(seated, 3)), 0, Action::Claim)).granted);
    assert_eq!(g.incarnation_counts().ship_leases, 1, "the row's own lease, no flight lease for a non-pilot seat");
}

/// §4.3 "The legacy-to-strict switch": a strict attach releases the actor's own legacy seats and lifts (the pose
/// walking, the legacy FlightControl released), keeps its other legacy leases, and touches no other actor's.
#[test]
fn a_strict_attach_releases_only_the_actors_own_legacy_seats_and_lifts() {
    let mut g = Grants::new([(17, Seat { ship: 4, pilot: true }), (18, Seat { ship: 5, pilot: true })]).unwrap();
    g.advance(1);
    g.attach(1, false).unwrap();
    g.attach(2, false).unwrap();
    for (actor, id, target) in [
        (1, 1, Resource::Seat(17)),
        (1, 2, Resource::Lift(3)),
        (1, 3, Resource::Pad(6)),
        (2, 1, Resource::Seat(18)),
    ] {
        assert!(g.decide(request(actor, id, target, 0, Action::Claim)).granted);
    }
    let pose = g.pose(1);
    g.detach(1);
    assert_eq!(g.lease(Resource::Seat(17)).holder, 1, "a legacy detach leaves its leases fenced (N5a)");
    let a = g.attach(1, true).unwrap();
    assert!(a.strict);
    assert_eq!((g.lease(Resource::Seat(17)).holder, g.lease(Resource::FlightControl(4)).holder), (0, 0));
    assert_eq!(g.lease(Resource::Lift(3)).holder, 0);
    assert_eq!(g.lease(Resource::Pad(6)).holder, 1);
    assert_eq!((g.pose(1).seat, g.pose(1).epoch), (0, pose.epoch + 1));
    assert_eq!(g.lease(Resource::Seat(18)).holder, 2, "another actor's seat is untouched");
    // The first strict claim is granted at once.
    let h = g.register(1, 4, 1, &[seat(1, true)]).unwrap();
    let t = g.decide(request(1, 9, Resource::ShipSeat(ship_resource(h, 1)), 0, Action::Claim));
    assert!(t.granted);
    assert_eq!(t.flight, Some(FlightFence { ship: 4, epoch: 1 }));
}

/// §4.4: ownership and liveness first; a held seat released (pose walking, the flight lease released) and everything
/// removed; a claim decided after the retirement denied; an exact retry returns its original terminal; a fresh
/// release on the retired handle denied with the actor's current pose.
#[test]
fn retirement_removes_everything_under_the_handle() {
    let mut g = grants();
    g.attach(1, true).unwrap();
    g.attach(2, true).unwrap();
    let h = g.register(1, 9, 1, &[seat(1, true), door(0)]).unwrap();
    let seat1 = Resource::ShipSeat(ship_resource(h, 1));
    assert_eq!(g.retire(2, 9, 1, false), Ok(None), "another attachment's incarnation: a no-op");
    assert_eq!(g.handle_of(1, 9, 1), Some(h));
    assert_eq!(g.retire(1, 9, 1, true), Err(Refusal::Invalid), "still live");
    let claim = request(1, 1, seat1, 0, Action::Claim);
    let granted = g.decide(claim);
    assert!(granted.granted);
    assert!(g.decide(request(1, 2, Resource::ShipDoor(ship_resource(h, 0)), 0, Action::Set(1))).granted);
    let pose = g.pose(1);
    assert_eq!(g.retire(1, 9, 1, false), Ok(Some(h)));
    assert_eq!((g.pose(1).seat, g.pose(1).epoch), (0, pose.epoch + 1));
    assert_eq!(g.incarnation_counts(), IncarnationCounts::default());
    assert_eq!(g.retire(1, 9, 1, false), Ok(None), "twice: a no-op");
    assert_eq!(g.decide(claim), granted, "the exact retry keeps its original terminal");
    assert_eq!(g.lease(seat1), Lease::default(), "no row");
    // A replacement seat claimed, then the old seat's delayed release: denied; the pose is the new seat's.
    let h2 = g.register(1, 9, 2, &[seat(1, true)]).unwrap();
    assert!(g.decide(request(1, 3, Resource::ShipSeat(ship_resource(h2, 1)), 0, Action::Claim)).granted);
    let seated = g.pose(1);
    assert!(!g.decide(request(1, 4, seat1, 1, Action::Release)).granted);
    assert_eq!(g.pose(1), seated);
    assert_eq!(seated.seat, ship_resource(h2, 1));
}

/// §4.5: detach retires every handle of a strict attachment (its seats released), leaves shared leases fenced, and a
/// re-attached actor can claim at once.
#[test]
fn detach_retires_a_strict_attachment() {
    let mut g = grants();
    g.attach(1, true).unwrap();
    let a = g.register(1, 9, 1, &[seat(1, true)]).unwrap();
    let b = g.register(1, 10, 1, &[seat(1, false)]).unwrap();
    assert!(g.decide(request(1, 1, Resource::ShipSeat(ship_resource(a, 1)), 0, Action::Claim)).granted);
    assert!(g.decide(request(1, 2, Resource::Pad(6), 0, Action::Claim)).granted);
    g.detach(1);
    assert_eq!(g.incarnation_counts(), IncarnationCounts::default());
    assert_eq!((g.pose(1).seat, g.lease(Resource::Pad(6)).holder), (0, 1));
    assert_eq!(g.handle_of(1, 10, 1), None);
    g.attach(1, true).unwrap();
    let c = g.register(1, 9, 1, &[seat(1, true)]).unwrap();
    assert!(c > b);
    assert!(g.decide(request(1, 3, Resource::ShipSeat(ship_resource(c, 1)), 0, Action::Claim)).granted);
}

/// Expiry releases a ship seat like a legacy one (its flight lease with it) and never expires the flight lease alone.
#[test]
fn a_ship_seat_expires_with_its_flight_control() {
    let mut g = grants();
    g.attach(1, true).unwrap();
    let h = g.register(1, 9, 1, &[seat(1, true)]).unwrap();
    assert!(g.decide(request(1, 1, Resource::ShipSeat(ship_resource(h, 1)), 0, Action::Claim)).granted);
    g.advance(2);
    assert!(g.decide(request(1, 2, Resource::ShipSeat(ship_resource(h, 1)), 1, Action::Renew)).granted);
    g.advance(1 + TTL_TICKS);
    assert_eq!(g.lease(Resource::ShipFlight(h)).holder, 1);
    g.advance(2 + TTL_TICKS);
    assert_eq!(g.lease(Resource::ShipFlight(h)), Lease { holder: 0, epoch: 2, expires: 0, value: 0 });
    assert_eq!(g.pose(1).seat, 0);
}
