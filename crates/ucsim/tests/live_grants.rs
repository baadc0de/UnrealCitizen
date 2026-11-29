//! Competing live sessions use independent schedulers and one process registrar.
use std::{
    ptr,
    sync::Barrier,
    thread,
    time::{Duration, Instant},
};
use ucsim::*;

struct Session(*mut UcSession);
// The ABI permits concurrent calls on a live handle. The scoped threads join before Drop.
unsafe impl Sync for Session {}

impl Session {
    fn open(token: u64, actor: u64) -> Self {
        let mut handle = ptr::null_mut();
        let cfg = UcConfig {
            registrar: token,
            actor,
            mode: UC_LIVE,
            ..UcConfig::toy()
        };
        retry(|| unsafe { uc_create(&cfg, &mut handle) });
        Self(handle)
    }
    fn submit(&self, cmd: &UcGrantCommand) -> UcGrantAdmission {
        let mut a = UcGrantAdmission::default();
        retry(|| unsafe { uc_grant_submit(self.0, cmd, &mut a) });
        a
    }
    fn read(&self, actor: u64) -> UcGrantView {
        let mut v = UcGrantView::default();
        retry(|| unsafe { uc_grant_read(self.0, UC_PAD, 8, actor, 1, &mut v) });
        v
    }
}
impl Drop for Session {
    fn drop(&mut self) {
        assert_eq!(unsafe { uc_destroy(self.0) }, UC_OK);
    }
}
fn retry(mut call: impl FnMut() -> u32) {
    let start = Instant::now();
    loop {
        let code = call();
        if code != UC_BUSY {
            assert_eq!(code, UC_OK);
            return;
        }
        assert!(start.elapsed() < Duration::from_secs(5));
        thread::yield_now();
    }
}

#[test]
fn simultaneous_live_claims_get_one_winner_and_reconnect_recovers_its_receipt() {
    let mut token = 0;
    assert_eq!(
        unsafe { uc_registrar_create(2, ptr::null(), 0, &mut token) },
        UC_OK
    );
    let cmd = UcGrantCommand {
        operation: UC_CLAIM,
        kind: UC_PAD,
        resource: 8,
        request_id: 1,
        ..Default::default()
    };
    {
        let clients = [Session::open(token, 1), Session::open(token, 2)];
        let barrier = Barrier::new(2);
        thread::scope(|scope| {
            for client in &clients {
                scope.spawn(|| {
                    barrier.wait();
                    assert_eq!(client.submit(&cmd).code, UC_ACCEPTED);
                });
            }
        });
        let start = Instant::now();
        loop {
            let views = [clients[1].read(1), clients[0].read(2)];
            if views.iter().all(|v| v.terminal != 0) {
                assert_eq!(views.iter().filter(|v| v.terminal == UC_GRANTED).count(), 1);
                assert_eq!(views.iter().filter(|v| v.terminal == UC_DENIED).count(), 1);
                assert_eq!(views[0].holder, views[1].holder);
                break;
            }
            assert!(start.elapsed() < Duration::from_secs(5));
            thread::sleep(Duration::from_millis(2));
        }
    }
    {
        let client = Session::open(token, 1);
        let original = client.read(1);
        let admission = client.submit(&cmd);
        let replay = client.read(1);
        assert_eq!(admission.due_tick, original.effective_tick);
        assert_eq!(
            (
                replay.terminal,
                replay.effective_tick,
                replay.terminal_epoch
            ),
            (
                original.terminal,
                original.effective_tick,
                original.terminal_epoch
            )
        );
    }
    assert_eq!(uc_registrar_destroy(token), UC_OK);
}
