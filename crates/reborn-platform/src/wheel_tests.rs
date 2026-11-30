use super::*;
use std::cell::RefCell;
use std::rc::Rc;

/// What a fake controller was asked, and what it answers.
#[derive(Default)]
struct Chip {
    frame: [u8; FRAME],
    writes: Vec<Vec<u8>>,
    reads: usize,
    fail: bool,
}

struct Fake(Rc<RefCell<Chip>>);

impl Bus for Fake {
    fn transfer(&mut self, out: &[u8], into: &mut [u8]) -> bool {
        let mut chip = self.0.borrow_mut();
        if chip.fail {
            return false;
        }
        if into.is_empty() {
            chip.writes.push(out.to_vec());
            if let [REG_MODE, mode] = out {
                chip.frame[REG_MODE as usize] = *mode;
            }
        } else {
            assert_eq!(
                out,
                &[0],
                "a read starts at register 0, in the same transaction"
            );
            assert_eq!(into.len(), FRAME);
            into.copy_from_slice(&chip.frame);
            chip.reads += 1;
        }
        true
    }
}

fn marker(name: &str) -> PathBuf {
    std::env::temp_dir()
        .join(format!("reborn-wheel-{}-{name}", std::process::id()))
        .join("wheel-test")
}

fn wheel(chip: &Rc<RefCell<Chip>>, name: &str) -> Wheel<Fake> {
    Wheel::new(Fake(Rc::clone(chip)), marker(name))
}

fn idle() -> Rc<RefCell<Chip>> {
    let chip = Chip {
        frame: [0xAA, 0x55, 0, 0, 0, 0, 1, 0, 0],
        ..Chip::default()
    };
    Rc::new(RefCell::new(chip))
}

#[test]
fn a_frame_gives_the_pad_mask_low_byte_first() {
    let sample = parse_frame(&[0xAA, 0x55, 0, 0, 0, 2, 1, 0b0000_0101, 0b0100_0001]);
    assert_eq!(
        sample,
        WheelSample {
            mask: 0x4105,
            mode: 2,
            valid: true
        }
    );
    let idle = parse_frame(&[0xAA, 0x55, 0, 0, 0, 0, 1, 0, 0]);
    assert_eq!((idle.mask, idle.mode, idle.valid), (0, 0, true));
}

#[test]
fn a_sleeping_chip_reads_as_not_valid() {
    let asleep = parse_frame(&[0xFF; FRAME]);
    assert!(!asleep.valid);
    assert!(!parse_frame(&[0; FRAME]).valid);
    assert!(!parse_frame(&[0xAA, 0, 0, 0, 0, 0, 0, 0, 0]).valid);
}

#[test]
fn the_bus_is_the_one_that_lists_the_controller() {
    let root = std::env::temp_dir().join(format!("reborn-wheel-bus-{}", std::process::id()));
    let _ = fs::remove_dir_all(&root);
    fs::create_dir_all(root.join("0-0030")).unwrap(); // the DAC
    assert_eq!(bus_path(&root), None);
    fs::create_dir_all(root.join("2-0051")).unwrap();
    assert_eq!(bus_path(&root), Some(PathBuf::from("/dev/i2c-2")));
    fs::remove_dir_all(root).unwrap();
    assert_eq!(bus_path(Path::new("/nonexistent/reborn")), None);
}

#[test]
fn nothing_is_written_until_the_screen_asks() {
    let chip = idle();
    let mut wheel = wheel(&chip, "quiet");
    let sample = wheel.sample().expect("a frame");
    assert!(sample.valid);
    assert!(chip.borrow().writes.is_empty());
    assert!(!wheel.is_on());
    wheel.leave();
    assert!(chip.borrow().writes.is_empty());
}

#[test]
fn entering_sets_the_test_mode_and_leaving_puts_it_back() {
    let chip = idle();
    let marker = marker("enter");
    let mut wheel = wheel(&chip, "enter");
    assert!(wheel.enter());
    assert!(marker.exists());
    assert_eq!(wheel.sample().map(|s| s.mode), Some(2));
    wheel.leave();
    assert!(!marker.exists());
    assert_eq!(chip.borrow().writes, vec![vec![5, 2], vec![5, 0]]);
    wheel.leave();
    assert_eq!(chip.borrow().writes.len(), 2, "leaving twice writes once");
    let _ = fs::remove_dir_all(marker.parent().unwrap());
}

#[test]
fn a_resume_that_resets_the_mode_is_set_again() {
    let chip = idle();
    let mut wheel = wheel(&chip, "resume");
    wheel.enter();
    // The kernel driver wrote 1 (suspend), then 0 (resume)
    chip.borrow_mut().frame[REG_MODE as usize] = 0;
    assert_eq!(wheel.sample().map(|s| s.mode), Some(0));
    assert_eq!(chip.borrow().writes.last(), Some(&vec![5, 2]));
    assert_eq!(wheel.sample().map(|s| s.mode), Some(2));
    let writes = chip.borrow().writes.len();
    wheel.sample();
    assert_eq!(
        chip.borrow().writes.len(),
        writes,
        "a frame in test mode writes nothing"
    );
}

#[test]
fn a_sleeping_chip_is_not_written_to() {
    let chip = idle();
    let mut wheel = wheel(&chip, "asleep");
    wheel.enter();
    chip.borrow_mut().frame = [0xFF; FRAME];
    let writes = chip.borrow().writes.len();
    assert_eq!(wheel.sample().map(|s| s.valid), Some(false));
    assert_eq!(chip.borrow().writes.len(), writes);
}

#[test]
fn a_bus_that_does_not_answer_gives_no_sample() {
    let chip = idle();
    let mut wheel = wheel(&chip, "fail");
    chip.borrow_mut().fail = true;
    assert_eq!(wheel.sample(), None);
    assert!(!wheel.enter());
}

#[test]
fn dropping_the_wheel_leaves_the_test_mode() {
    let chip = idle();
    let marker = marker("drop");
    {
        let mut wheel = wheel(&chip, "drop");
        wheel.enter();
        assert!(marker.exists());
    }
    assert_eq!(chip.borrow().writes.last(), Some(&vec![5, 0]));
    assert!(!marker.exists());
    let _ = fs::remove_dir_all(marker.parent().unwrap());
}

#[test]
fn a_crash_is_undone_at_the_next_start_only_when_the_marker_is_there() {
    let chip = idle();
    let marker = marker("crash");
    recover_with(Fake(Rc::clone(&chip)), &marker);
    assert!(
        chip.borrow().writes.is_empty(),
        "no marker: the controller is left alone"
    );
    fs::create_dir_all(marker.parent().unwrap()).unwrap();
    fs::write(&marker, b"2\n").unwrap();
    recover_with(Fake(Rc::clone(&chip)), &marker);
    assert_eq!(chip.borrow().writes, vec![vec![5, 0]]);
    assert!(!marker.exists());
    let _ = fs::remove_dir_all(marker.parent().unwrap());
}

#[test]
fn a_mode_that_would_not_switch_back_keeps_the_marker_for_another_try() {
    let chip = idle();
    let marker = marker("stuck");
    {
        let mut wheel = wheel(&chip, "stuck");
        wheel.enter();
        chip.borrow_mut().fail = true;
        wheel.leave();
        assert!(wheel.is_on());
        assert!(marker.exists());
        chip.borrow_mut().fail = false;
    }
    assert_eq!(
        chip.borrow().writes.last(),
        Some(&vec![5, 0]),
        "dropping tries again"
    );
    assert!(!marker.exists());

    // A start on which the controller does not answer leaves the marker for the next one
    fs::write(&marker, b"2\n").unwrap();
    chip.borrow_mut().fail = true;
    recover_with(Fake(Rc::clone(&chip)), &marker);
    assert!(marker.exists());
    let _ = fs::remove_dir_all(marker.parent().unwrap());
}
