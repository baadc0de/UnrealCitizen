//! Registrar invariants at sealed ticks, including retries across a handoff.
use uc_rules::grants::*;

const SEAT: Resource = Resource::Seat(7);
const SHIP: Resource = Resource::FlightControl(9);

fn request(actor: u64, id: u64, target: Resource, epoch: u64, action: Action) -> Request {
    Request {
        actor,
        id,
        target,
        epoch,
        action,
    }
}

#[test]
fn exclusive_races_replay_both_outcomes_and_fence_release_and_expiry() {
    for target in [
        SEAT,
        Resource::Door(1),
        Resource::Pad(1),
        Resource::Garage(1),
    ] {
        let mut g = Grants::new([(
            7,
            Seat {
                ship: 9,
                pilot: false,
            },
        )])
        .unwrap();
        g.advance(3);
        let win = request(2, 1, target, 0, Action::Claim);
        let lose = request(1, 1, target, 0, Action::Claim);
        let first = g.decide(win);
        assert!(first.granted);
        assert_eq!((first.tick, first.epoch), (3, 1));
        let denied = g.decide(lose);
        assert!(!denied.granted);
        assert!(!g.decide(request(1, 2, target, 1, Action::Release)).granted);
        assert!(!g.decide(request(2, 2, target, 0, Action::Release)).granted);
        g.advance(3 + TTL_TICKS - 1);
        assert_eq!(g.lease(target).holder, 2);
        g.advance(3 + TTL_TICKS);
        assert_eq!((g.lease(target).holder, g.lease(target).epoch), (0, 2));
        assert_eq!(g.decide(win), first);
        assert_eq!(g.decide(lose), denied);
        assert!(!g.decide(request(2, 3, target, 1, Action::Use(101))).granted);
        assert!(g.decide(request(1, 3, target, 2, Action::Claim)).granted);
    }
}

#[test]
fn pilot_membership_and_control_change_together_and_walk_samples_are_fenced() {
    let mut g = Grants::new([
        (
            7,
            Seat {
                ship: 9,
                pilot: true,
            },
        ),
        (
            8,
            Seat {
                ship: 9,
                pilot: true,
            },
        ),
    ])
    .unwrap();
    let walk = |id, epoch, x| request(1, id, Resource::Pose(1), epoch, Action::Use(x));
    assert!(g.decide(walk(1, 1, 17)).granted);
    assert!(g.decide(request(1, 2, SEAT, 0, Action::Claim)).granted);
    assert_eq!(
        (g.pose(1).seat, g.pose(1).frame, g.pose(1).epoch),
        (7, 9, 2)
    );
    assert_eq!(g.pose(1).mode(), Movement::Seated);
    assert_eq!(g.lease(SHIP).holder, 1);
    assert_eq!(
        g.outcome(1, 2).unwrap().flight,
        Some(FlightFence { ship: 9, epoch: 1 })
    );
    assert!(
        !g.decide(request(2, 1, Resource::Seat(8), 0, Action::Claim))
            .granted
    );
    assert!(!g.decide(request(1, 3, SHIP, 1, Action::Release)).granted);
    assert!(g.decide(request(1, 4, SHIP, 1, Action::Use(42))).granted);
    assert!(!g.decide(walk(5, 1, 99)).granted);
    assert!(g.decide(request(1, 6, SEAT, 1, Action::Release)).granted);
    assert_eq!(
        (g.pose(1).frame, g.pose(1).epoch, g.pose(1).mode()),
        (0, 3, Movement::Walking)
    );
    assert_eq!(g.lease(SHIP).holder, 0);
    assert!(g.decide(request(2, 2, SEAT, 2, Action::Claim)).granted);
    assert!(!g.decide(request(1, 7, SHIP, 1, Action::Use(99))).granted);
    assert!(!g.decide(walk(8, 1, 99)).granted);
    assert!(g.decide(walk(9, 3, 3)).granted);
    assert_eq!(g.pose(1).x_mm, 3);
    g.advance(TTL_TICKS);
    assert_eq!(
        (g.pose(2).mode(), g.lease(SHIP).holder),
        (Movement::Walking, 0)
    );
    // Another pilot socket on the same ship has an independent seat epoch.
    let next = g.decide(request(2, 3, Resource::Seat(8), 0, Action::Claim));
    assert_eq!(
        (next.epoch, next.flight),
        (1, Some(FlightFence { ship: 9, epoch: 5 }))
    );
    assert_eq!(g.outcome(1, 2).unwrap().flight.unwrap().epoch, 1);
}

#[test]
fn zero_resource_ids_cannot_acquire_a_lease() {
    let mut rules = Grants::new([]).unwrap();
    for (index, resource) in [Resource::Door(0), Resource::Pad(0), Resource::Garage(0)]
        .into_iter()
        .enumerate()
    {
        assert!(
            !rules
                .decide(request(1, index as u64 + 1, resource, 0, Action::Claim))
                .granted
        );
    }
}

#[test]
fn passenger_has_no_control_and_reserved_claim_cannot_be_acquired() {
    let mut g = Grants::new([(
        7,
        Seat {
            ship: 9,
            pilot: false,
        },
    )])
    .unwrap();
    assert!(g.decide(request(1, 1, SEAT, 0, Action::Claim)).granted);
    assert_eq!(g.lease(SHIP).holder, 0);
    for (id, target) in [
        (2, SHIP),
        (3, Resource::ContactGroup(9)),
        (4, Resource::Seat(99)),
    ] {
        assert!(!g.decide(request(1, id, target, 0, Action::Claim)).granted);
    }
}
