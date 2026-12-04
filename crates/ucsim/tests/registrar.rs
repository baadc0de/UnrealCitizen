//! Drive two clients and a late observer through the negotiated C function table.
use std::{mem::MaybeUninit, ptr};
use ucsim::*;

#[test]
fn shared_delay_retry_stop_and_late_join_through_the_abi() {
    unsafe {
        let mut storage = MaybeUninit::uninit();
        assert_eq!(
            uc_get_api(
                UC_ABI_VERSION,
                size_of::<UcApi>() as u32,
                storage.as_mut_ptr()
            ),
            UC_OK
        );
        let api = storage.assume_init();
        assert_ne!(api.capabilities & UC_CAP_GRANTS, 0);
        let seat = UcSeatSpec {
            seat: 17,
            ship: 4,
            pilot: 1,
            ..Default::default()
        };
        let mut token = 0;
        assert_eq!((api.registrar_create)(2, &seat, 1, &mut token), UC_OK);
        let open = |actor| {
            let config = UcConfig {
                registrar: token,
                actor,
                ..api.toy_config
            };
            let mut s = ptr::null_mut();
            assert_eq!((api.create)(&config, &mut s), UC_OK);
            s
        };
        let first = open(1);
        let second = open(2);
        let submit = |s, id| {
            let command = UcGrantCommand {
                request_id: id,
                operation: UC_CLAIM,
                kind: UC_SEAT,
                resource: 17,
                ..Default::default()
            };
            let mut a = UcGrantAdmission::default();
            assert_eq!((api.grant_submit)(s, &command, &mut a), UC_OK);
            a
        };
        let read = |s, actor, id| {
            let mut v = UcGrantView::default();
            assert_eq!((api.grant_read)(s, UC_SEAT, 17, actor, id, &mut v), UC_OK);
            v
        };
        let admission = submit(first, 1);
        assert_eq!(submit(first, 1), admission);
        submit(second, 1);
        assert_eq!((api.step)(second, 1), UC_OK);
        assert_eq!(read(first, 1, 1).terminal, 0);
        assert_eq!((api.step)(first, 2), UC_OK);
        let observer = open(3);
        let won = read(observer, 1, 1);
        assert_eq!(
            (
                won.holder,
                won.terminal,
                won.terminal_epoch,
                won.effective_tick
            ),
            (1, UC_GRANTED, 1, 2)
        );
        assert_eq!(
            (won.seat, won.frame, won.pose_epoch, won.movement),
            (17, 4, 2, UC_SEATED)
        );
        assert_eq!(
            (won.actor, won.request_id, won.flight_ship, won.flight_epoch),
            (1, 1, 4, 1)
        );
        assert_eq!(read(second, 1, 1), won);
        assert_eq!(read(second, 2, 1).terminal, UC_DENIED);
        assert_eq!(submit(first, 1), admission);
        assert_eq!(read(first, 1, 1), won);
        for id in 2..2 + u64::from(UC_QUEUE_CAPACITY) {
            submit(second, id);
        }
        let mut reply = UcGrantAdmission::default();
        let full = UcGrantCommand {
            operation: UC_CLAIM,
            kind: UC_PAD,
            resource: 9,
            request_id: 1000,
            ..Default::default()
        };
        assert_eq!((api.grant_submit)(first, &full, &mut reply), UC_FULL);
        // Idempotency checks precede capacity checks, including conflicting reuse.
        assert_eq!(submit(first, 1), admission);
        let conflict = UcGrantCommand {
            request_id: 1,
            ..full
        };
        assert_eq!((api.grant_submit)(first, &conflict, &mut reply), UC_INVALID);
        assert_eq!((api.stop)(second), UC_OK);
        assert_eq!((api.grant_submit)(first, &full, &mut reply), UC_OK);
        assert_eq!(read(observer, 2, 2).terminal, UC_DENIED);
        let mut needed = 0;
        assert_eq!(
            (api.checkpoint)(first, ptr::null_mut(), 0, &mut needed),
            UC_UNSUPPORTED
        );
        // A bound session takes its seats from the registrar: the world's test-seat command is refused at admission.
        let mut legacy = UcCommand::new(UC_CLAIM, 1);
        legacy.header.source_seq = 1;
        legacy.header.request_id = 1;
        legacy.header.target_tick = 1_000;
        legacy.payload.seat = UcSeatTarget {
            ship: 4,
            ship_generation: 1,
        };
        let mut a = UcAdmission::default();
        assert_eq!((api.submit)(first, &legacy, 1, &mut a), UC_OK);
        assert_eq!(a.code, UC_BAD_COMMAND);
        assert_eq!((api.registrar_destroy)(token), UC_BUSY);
        for s in [first, second, observer] {
            assert_eq!((api.destroy)(s), UC_OK);
        }
        assert_eq!((api.registrar_destroy)(token), UC_OK);
        let mut stale = ptr::null_mut();
        assert_eq!(
            (api.create)(
                &UcConfig {
                    registrar: token,
                    actor: 1,
                    ..api.toy_config
                },
                &mut stale
            ),
            UC_INVALID
        );
    }
}

#[test]
fn independent_registrars_late_seats_and_renewal_through_the_abi() {
    unsafe {
        let mut storage = MaybeUninit::uninit();
        assert_eq!(
            uc_get_api(
                UC_ABI_VERSION,
                size_of::<UcApi>() as u32,
                storage.as_mut_ptr()
            ),
            UC_OK
        );
        let api = storage.assume_init();
        assert_eq!(api.size as usize, size_of::<UcApi>());
        assert_ne!(api.capabilities & UC_CAP_RENEW, 0);
        assert_ne!(api.capabilities & UC_CAP_SEAT_CATALOG, 0);
        // Two registrars live at once (a game's and a corpus run's): each keeps its own leases.
        let (mut game, mut corpus) = (0, 0);
        assert_eq!((api.registrar_create)(1, ptr::null(), 0, &mut game), UC_OK);
        assert_eq!(
            (api.registrar_create)(1, ptr::null(), 0, &mut corpus),
            UC_OK
        );
        assert_ne!(game, corpus);
        let open = |token, actor| {
            let config = UcConfig {
                registrar: token,
                actor,
                ..api.toy_config
            };
            let mut s = ptr::null_mut();
            assert_eq!((api.create)(&config, &mut s), UC_OK);
            s
        };
        let a = open(game, 1);
        let b = open(corpus, 1); // the same actor on another registrar
        let command = |operation, id, epoch| UcGrantCommand {
            operation,
            kind: UC_SEAT,
            resource: 17,
            request_id: id,
            epoch,
            ..Default::default()
        };
        let submit = |s, c: UcGrantCommand| {
            let mut out = UcGrantAdmission::default();
            assert_eq!((api.grant_submit)(s, &c, &mut out), UC_OK);
            out
        };
        let read = |s, id| {
            let mut v = UcGrantView::default();
            assert_eq!((api.grant_read)(s, UC_SEAT, 17, 1, id, &mut v), UC_OK);
            v
        };
        // No seat yet: the claim is denied.
        submit(a, command(UC_CLAIM, 1, 0));
        assert_eq!((api.step)(a, 1), UC_OK);
        assert_eq!(read(a, 1).terminal, UC_DENIED);
        // The seat registered after creation, twice (two game instances); a conflicting mapping is refused.
        let seat = UcSeatSpec {
            seat: 17,
            ship: 4,
            pilot: 1,
            ..Default::default()
        };
        assert_eq!((api.registrar_seats)(game, &seat, 1), UC_OK);
        assert_eq!((api.registrar_seats)(game, &seat, 1), UC_OK);
        let other = UcSeatSpec { ship: 5, ..seat };
        assert_eq!((api.registrar_seats)(game, &other, 1), UC_INVALID);
        assert_eq!((api.registrar_seats)(0, &seat, 1), UC_INVALID);
        submit(a, command(UC_CLAIM, 2, 0));
        assert_eq!((api.step)(a, 1), UC_OK);
        let won = read(a, 2);
        assert_eq!(
            (won.terminal, won.holder, won.flight_ship),
            (UC_GRANTED, 1, 4)
        );
        let expires = won.expires;
        // The other registrar has no such seat and no lease.
        submit(b, command(UC_CLAIM, 1, 0));
        assert_eq!((api.step)(b, 1), UC_OK);
        assert_eq!(read(b, 1).terminal, UC_DENIED);
        // Renewal keeps the fence and moves the expiry; a renewal with a stale fence is denied.
        assert_eq!((api.step)(a, 10), UC_OK);
        submit(a, command(UC_RENEW, 3, won.epoch));
        submit(a, command(UC_RENEW, 4, won.epoch - 1));
        assert_eq!((api.step)(a, 1), UC_OK);
        let renewed = read(a, 3);
        assert_eq!((renewed.terminal, renewed.epoch), (UC_GRANTED, won.epoch));
        assert!(renewed.expires > expires);
        assert_eq!(read(a, 4).terminal, UC_DENIED);
        let mut bad = UcGrantAdmission::default();
        let valued = UcGrantCommand {
            value: 1,
            ..command(UC_RENEW, 5, won.epoch)
        };
        assert_eq!((api.grant_submit)(a, &valued, &mut bad), UC_INVALID);
        for s in [a, b] {
            assert_eq!((api.destroy)(s), UC_OK);
        }
        assert_eq!((api.registrar_destroy)(game), UC_OK);
        assert_eq!((api.registrar_destroy)(corpus), UC_OK);
        assert_eq!((api.registrar_seats)(game, &seat, 1), UC_INVALID);
    }
}

#[test]
fn atomic_set_and_lift_claims_through_the_abi() {
    let mut token = 0;
    assert_eq!(
        unsafe { uc_registrar_create(1, ptr::null(), 0, &mut token) },
        UC_OK
    );
    let open = |actor| {
        let config = UcConfig {
            registrar: token,
            actor,
            ..UcConfig::toy()
        };
        let mut s = ptr::null_mut();
        assert_eq!(unsafe { uc_create(&config, &mut s) }, UC_OK);
        s
    };
    let (a, b) = (open(1), open(2));
    let submit = |s, operation, kind, id, epoch, value| {
        let c = UcGrantCommand {
            operation,
            kind,
            resource: 33,
            request_id: id,
            epoch,
            value,
            ..Default::default()
        };
        let mut out = UcGrantAdmission::default();
        assert_eq!(unsafe { uc_grant_submit(s, &c, &mut out) }, UC_OK);
    };
    let read = |s, kind, actor, id| {
        let mut v = UcGrantView::default();
        assert_eq!(
            unsafe { uc_grant_read(s, kind, 33, actor, id, &mut v) },
            UC_OK
        );
        v
    };
    // Two writers at epoch 0: one atomic write wins, the other is stale; the value and epoch are the winner's.
    submit(a, UC_SET, UC_DOOR, 1, 0, 2);
    submit(b, UC_SET, UC_DOOR, 1, 0, 1);
    assert_eq!(unsafe { uc_step(a, 1) }, UC_OK);
    let won = read(a, UC_DOOR, 1, 1);
    assert_eq!(
        (won.terminal, won.terminal_epoch, won.holder, won.value),
        (UC_GRANTED, 1, 0, 2)
    );
    assert_eq!(read(b, UC_DOOR, 2, 1).terminal, UC_DENIED);
    // A lift: one claim wins, its holder sets the target stop, then releases.
    submit(a, UC_CLAIM, UC_LIFT, 2, 0, 0);
    submit(b, UC_CLAIM, UC_LIFT, 2, 0, 0);
    submit(a, UC_USE, UC_LIFT, 3, 1, 4);
    assert_eq!(unsafe { uc_step(a, 1) }, UC_OK);
    let lift = read(b, UC_LIFT, 1, 3);
    assert_eq!((lift.terminal, lift.holder, lift.value), (UC_GRANTED, 1, 4));
    assert_eq!(read(b, UC_LIFT, 2, 2).terminal, UC_DENIED);
    for s in [a, b] {
        assert_eq!(unsafe { uc_destroy(s) }, UC_OK);
    }
    assert_eq!(uc_registrar_destroy(token), UC_OK);
}
