use super::*;

fn pads(list: &[usize]) -> u16 {
    list.iter().fold(0, |mask, pad| mask | 1 << pad)
}

fn near(a: f64, b: f64) -> bool {
    (a - b).abs() < 1e-9
}

#[test]
fn the_four_buttons_sit_a_quarter_turn_apart() {
    // Menu, Next, Play/Pause and Previous: pads 3.75, 7.5, 11.25 and 15 (0)
    assert!(near(pad_turns(3.75), 0.0));
    assert!(near(pad_turns(7.5), 0.25));
    assert!(near(pad_turns(11.25), 0.5));
    assert!(near(pad_turns(15.0), 0.75));
    assert!(near(pad_turns(0.0), 0.75));
    // Positions: a half rounds up, on every one of the four marks
    assert_eq!(position(0.0, POSITIONS), 0);
    assert_eq!(position(0.25, POSITIONS), 8);
    assert_eq!(position(0.5, POSITIONS), 15);
    assert_eq!(position(0.75, POSITIONS), 23);
    assert_eq!(position(0.999, POSITIONS), 0);
}

#[test]
fn one_pad_is_at_its_own_place_and_two_neighbours_between() {
    for pad in 0..PADS {
        let t = turns(pads(&[pad])).expect("a lit pad has a place");
        assert!(
            near(wrap(t - pad_turns(pad as f64)), 0.0)
                || near(wrap(t - pad_turns(pad as f64)), 1.0)
        );
    }
    let between = turns(pads(&[4, 5])).expect("two pads");
    assert!((between - pad_turns(4.5)).abs() < 1e-9);
    // Across the top of the numbering: pads 14 and 0 meet at 14.5
    let wrapped = turns(pads(&[14, 0])).expect("two pads");
    assert!((wrapped - pad_turns(14.5)).abs() < 1e-9);
}

#[test]
fn no_pad_and_every_pad_have_no_place() {
    assert_eq!(turns(0), None);
    assert_eq!(turns(MASK), None);
    assert_eq!(centre(0), None);
}

#[test]
fn the_shortest_way_round_the_ring() {
    assert_eq!(shortest(0, 29, POSITIONS), -1);
    assert_eq!(shortest(29, 0, POSITIONS), 1);
    assert_eq!(shortest(0, 15, POSITIONS), 15);
    assert_eq!(shortest(15, 0, POSITIONS), 15);
    assert_eq!(shortest(0, 16, POSITIONS), -14);
    assert_eq!(shortest(7, 7, POSITIONS), 0);
}

#[test]
fn neighbouring_pads_are_one_group_and_a_gap_of_one_joins() {
    assert_eq!(groups(0).as_slice(), &[] as &[u16]);
    assert_eq!(groups(pads(&[3])).as_slice(), &[pads(&[3])]);
    assert_eq!(groups(pads(&[3, 4, 5])).as_slice(), &[pads(&[3, 4, 5])]);
    // One empty pad between two lit ones: one thumb
    assert_eq!(groups(pads(&[3, 5])).as_slice(), &[pads(&[3, 5])]);
    // Two empty pads: two fingers
    let two = groups(pads(&[3, 6]));
    assert_eq!(two.as_slice().len(), 2);
    assert!(two.as_slice().contains(&pads(&[3])) && two.as_slice().contains(&pads(&[6])));
}

#[test]
fn groups_join_across_the_top_of_the_numbering() {
    assert_eq!(groups(pads(&[14, 0])).as_slice(), &[pads(&[14, 0])]);
    assert_eq!(groups(pads(&[14, 1])).as_slice(), &[pads(&[14, 1])]);
    assert_eq!(groups(pads(&[13, 1])).as_slice().len(), 2);
    assert_eq!(groups(MASK).as_slice(), &[MASK]);
    // The most a mask can hold: every third pad
    assert_eq!(groups(pads(&[0, 3, 6, 9, 12])).as_slice().len(), 5);
    assert_eq!(groups(pads(&[0, 2, 4, 6, 8, 10, 12])).as_slice().len(), 1);
}

#[test]
fn a_mask_outside_the_pads_is_ignored() {
    assert_eq!(groups(0x8000).as_slice().len(), 0);
    let mut test = WheelTest::default();
    test.update(0x8000 | pads(&[2]), 0);
    assert_eq!(test.mask, pads(&[2]));
}

#[test]
fn the_decoder_follows_the_group_nearest_to_the_last_position() {
    let mask = pads(&[2, 3, 9]);
    let mut decoder = Decoder::default();
    let first = decoder.read(mask, None).expect("a position");
    // With nothing followed yet the group with more pads wins
    assert_eq!(first, centre(pads(&[2, 3])).expect("a position"));
    assert_eq!(decoder.last_groups, 2);
    // A thumb that was at the single pad stays with it
    let near_nine = centre(pads(&[9])).expect("a position");
    assert_eq!(decoder.read(mask, Some(near_nine)), Some(near_nine));
    assert_eq!(decoder.read(0, Some(near_nine)), None);
    assert_eq!(decoder.last_groups, 0);
    assert_eq!(decoder.read(MASK, None), None);
    assert_eq!(decoder.last_groups, 0);
}

#[test]
fn the_trail_fades_and_forgets_the_oldest() {
    let mut trail = Trail::<3>::default();
    assert!(trail.is_empty());
    for (i, time) in [100u64, 200, 300, 400].into_iter().enumerate() {
        trail.add(i as f64 / 10.0, time);
    }
    assert_eq!(trail.len(), 3);
    assert!(near(trail.turn(0), 0.1));
    assert!(near(trail.turn(2), 0.3));
    assert!((trail.strength(2, 400) - 1.0).abs() < 1e-6);
    assert!((trail.strength(2, 625) - 0.5).abs() < 1e-6);
    assert_eq!(trail.strength(2, 400 + TRAIL_MS), 0.0);
    // A time that has not come yet shows nothing
    assert_eq!(trail.strength(2, 10), 0.0);
    trail.clear();
    assert!(trail.is_empty());
}

#[test]
fn a_full_turn_of_single_pads_travels_one_turn() {
    let mut test = WheelTest::default();
    for pad in (0..PADS).chain([0]) {
        test.update(pads(&[pad]), 10);
    }
    assert_eq!(turn_text(test.travel), "+1.00");
    assert_eq!(test.reads, 16);
    // Back round the other way
    let mut back = WheelTest::default();
    for pad in (0..PADS).rev().chain([PADS - 1]) {
        back.update(pads(&[pad]), 10);
    }
    assert_eq!(turn_text(back.travel), "-1.00");
}

#[test]
fn a_lift_ends_the_touch_and_leaves_a_trail() {
    let mut test = WheelTest::default();
    test.update(pads(&[2]), 0);
    test.update(pads(&[2, 3]), 20);
    test.update(pads(&[3]), 40);
    assert!(test.travel > 0);
    assert_eq!(test.trail.len(), 2);
    test.update(0, 60);
    assert_eq!(test.position, None);
    assert_eq!(test.centre, None);
    assert_eq!(test.travel, 0);
    assert_eq!(test.groups(), 0);
    // The place the thumb left last joined the trail
    assert_eq!(test.trail.len(), 3);
    // A new touch starts at zero travel
    test.update(pads(&[8]), 80);
    assert_eq!(test.travel, 0);
}

#[test]
fn two_fingers_show_two_groups_and_the_chosen_one() {
    let mut test = WheelTest::default();
    test.update(pads(&[1, 2]), 0);
    test.update(pads(&[1, 2, 8, 9]), 20);
    assert_eq!(test.groups(), 2);
    // The thumb stayed with the first group
    let kept = centre(pads(&[1, 2])).expect("a position");
    assert_eq!(test.position, Some(kept));
    assert!(near(
        test.centre.expect("a centre"),
        f64::from(kept) / f64::from(POSITIONS)
    ));
}

#[test]
fn leaving_the_screen_forgets_the_touch() {
    let mut test = WheelTest::default();
    test.update(pads(&[5]), 0);
    test.update(pads(&[6]), 20);
    test.release();
    assert_eq!((test.mask, test.position, test.travel), (0, None, 0));
    test.update(pads(&[12]), 40);
    assert_eq!(test.travel, 0);
}

#[test]
fn degrees_show_a_decimal_only_when_they_are_not_whole() {
    assert_eq!(degrees(0.0), "0°");
    assert_eq!(degrees(90.0), "90°");
    assert_eq!(degrees(96.0000001), "96°");
    assert_eq!(degrees(22.5), "22.5°");
    assert_eq!(degrees(348.04), "348.0°");
    assert_eq!(turn_text(0), "+0.00");
    assert_eq!(turn_text(-15), "-0.50");
}
