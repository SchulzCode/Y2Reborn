use crate::wheel_test::{Contact, Touching};

fn run(reads: &[bool]) -> Vec<Option<Contact>> {
    let mut touching = Touching::default();
    reads
        .iter()
        .map(|&touched| touching.read(touched))
        .collect()
}

/// The thumb comes down once and leaves once, however long it stays.
#[test]
fn a_touch_is_one_down_and_one_up() {
    use Contact::{Down, Up};
    assert_eq!(
        run(&[false, true, true, true, false, false, false]),
        [None, Some(Down), None, None, Some(Up), None, None]
    );
}

/// The lift is told on the first empty read (the click must not lag), and a touch after it is a new one.
#[test]
fn the_first_empty_read_is_the_lift() {
    use Contact::{Down, Up};
    assert_eq!(
        run(&[true, false, true, true, false, false]),
        [Some(Down), Some(Up), Some(Down), None, Some(Up), None]
    );
}

/// An idle screen reads nothing and clicks nothing.
#[test]
fn no_touch_no_feel() {
    assert!(run(&[false; 10]).iter().all(Option::is_none));
}
