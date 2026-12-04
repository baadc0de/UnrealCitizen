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

#[test]
fn the_holder_renews_with_its_fence_and_a_pilot_renewal_keeps_flight_control() {
    let mut g = Grants::new([(
        7,
        Seat {
            ship: 9,
            pilot: true,
        },
    )])
    .unwrap();
    g.advance(10);
    assert!(g.decide(request(1, 1, SEAT, 0, Action::Claim)).granted);
    assert_eq!(g.lease(SEAT).expires, 10 + TTL_TICKS);
    // Half a lease later the holder renews: the expiry moves, the fences do not.
    g.advance(10 + TTL_TICKS / 2);
    let renewed = g.decide(request(1, 2, SEAT, 1, Action::Renew));
    assert!(renewed.granted);
    assert_eq!(renewed.epoch, 1);
    assert_eq!(
        (
            g.lease(SEAT).expires,
            g.lease(SHIP).expires,
            g.lease(SHIP).epoch
        ),
        (
            10 + TTL_TICKS / 2 + TTL_TICKS,
            10 + TTL_TICKS / 2 + TTL_TICKS,
            1
        )
    );
    assert_eq!(g.pose(1).epoch, 2);
    // Not the holder, a stale fence, the flight lease alone and a pose: denied, nothing changes.
    assert!(!g.decide(request(2, 1, SEAT, 1, Action::Renew)).granted);
    assert!(!g.decide(request(1, 3, SEAT, 0, Action::Renew)).granted);
    assert!(!g.decide(request(1, 4, SHIP, 1, Action::Renew)).granted);
    assert!(
        !g.decide(request(1, 5, Resource::Pose(1), 2, Action::Renew))
            .granted
    );
    // The original lease would have expired here; the renewed one holds until its new deadline.
    g.advance(10 + TTL_TICKS);
    assert_eq!((g.lease(SEAT).holder, g.lease(SHIP).holder), (1, 1));
    g.advance(10 + TTL_TICKS / 2 + TTL_TICKS);
    assert_eq!((g.lease(SEAT).holder, g.lease(SHIP).holder), (0, 0));
    assert_eq!(g.pose(1).mode(), Movement::Walking);
    // An exact retry of the renewal returns its original outcome.
    assert_eq!(g.decide(request(1, 2, SEAT, 1, Action::Renew)), renewed);
}

#[test]
fn seats_registered_later_join_the_catalog_and_conflicts_are_refused() {
    let mut g = Grants::new([]).unwrap();
    assert!(!g.decide(request(1, 1, SEAT, 0, Action::Claim)).granted);
    let pilot = Seat {
        ship: 9,
        pilot: true,
    };
    assert!(g.add_seats([(7, pilot)]));
    // The same mapping again (a second game instance) is accepted; another ship or role for the socket is not, and a
    // refused batch adds nothing.
    assert!(g.add_seats([(7, pilot)]));
    assert!(!g.add_seats([
        (8, pilot),
        (
            7,
            Seat {
                ship: 10,
                pilot: true
            }
        )
    ]));
    assert!(!g.add_seats([(0, pilot)]));
    assert!(!g.add_seats([(
        8,
        Seat {
            ship: 0,
            pilot: false
        }
    )]));
    assert!(g.decide(request(1, 2, SEAT, 0, Action::Claim)).granted);
    assert!(
        !g.decide(request(2, 1, Resource::Seat(8), 0, Action::Claim))
            .granted
    );
    assert_eq!(g.lease(SHIP).holder, 1);
}

#[test]
fn a_lift_is_one_claimable_resource_with_a_fenced_target() {
    let lift = Resource::Lift(5);
    let mut g = Grants::new([]).unwrap();
    assert!(g.decide(request(1, 1, lift, 0, Action::Claim)).granted);
    assert!(!g.decide(request(2, 1, lift, 0, Action::Claim)).granted);
    // The holder sets the carriage's target stop under its fence; another actor cannot.
    assert!(g.decide(request(1, 2, lift, 1, Action::Use(3))).granted);
    assert!(!g.decide(request(2, 2, lift, 1, Action::Use(1))).granted);
    assert_eq!((g.lease(lift).holder, g.lease(lift).value), (1, 3));
    assert!(g.decide(request(1, 3, lift, 1, Action::Release)).granted);
    assert!(g.decide(request(2, 3, lift, 2, Action::Claim)).granted);
    assert!(
        !g.decide(request(1, 4, Resource::Lift(0), 0, Action::Claim))
            .granted
    );
}

#[test]
fn set_is_one_atomic_fenced_write_and_a_stale_writer_loses() {
    let door = Resource::Door(9);
    let mut g = Grants::new([]).unwrap();
    // Two writers observed epoch 0: the first wins and moves the epoch, the second is stale.
    let first = g.decide(request(1, 1, door, 0, Action::Set(2)));
    let second = g.decide(request(2, 1, door, 0, Action::Set(1)));
    assert!(first.granted && !second.granted);
    assert_eq!(first.epoch, 1);
    assert_eq!(
        (
            g.lease(door).epoch,
            g.lease(door).value,
            g.lease(door).holder
        ),
        (1, 2, 0)
    );
    // A later writer with the current fence wins; the stalled first writer's retry under its old fence is its
    // original outcome, and a new request under the old fence is denied.
    assert!(g.decide(request(2, 2, door, 1, Action::Set(1))).granted);
    assert_eq!(g.decide(request(1, 1, door, 0, Action::Set(2))), first);
    assert!(!g.decide(request(1, 2, door, 1, Action::Set(4))).granted);
    assert_eq!((g.lease(door).epoch, g.lease(door).value), (2, 1));
    // A held resource cannot be set past its holder, nor a seat, pose or flight control.
    assert!(g.decide(request(3, 1, door, 2, Action::Claim)).granted);
    assert!(!g.decide(request(1, 3, door, 3, Action::Set(4))).granted);
    for (id, target) in [
        (4, Resource::Pose(1)),
        (5, Resource::FlightControl(1)),
        (6, Resource::Seat(1)),
        (7, Resource::Door(0)),
    ] {
        assert!(!g.decide(request(1, id, target, 0, Action::Set(1))).granted);
    }
}
