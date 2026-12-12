//! Annex-B to AVCC, which is the form a QuickTime container stores.

/// Each NAL unit of an Annex-B stream, without its start code.
pub(crate) fn nal_units(stream: &[u8]) -> Vec<&[u8]> {
    let mut starts = Vec::new();
    let mut i = 0;
    while i + 3 <= stream.len() {
        let three = stream[i] == 0 && stream[i + 1] == 0 && stream[i + 2] == 1;
        if three {
            starts.push((i, 3));
            i += 3;
            continue;
        }
        i += 1;
    }
    let mut units = Vec::with_capacity(starts.len());
    for (n, (at, code)) in starts.iter().enumerate() {
        let from = at + code;
        let mut to = starts.get(n + 1).map_or(stream.len(), |(next, _)| *next);
        // A four byte start code is a three byte one with a zero before it.
        if to > from && stream[to - 1] == 0 {
            to -= 1;
        }
        if to > from {
            units.push(&stream[from..to]);
        }
    }
    units
}

/// The same units, each behind a four byte big-endian length.
pub(crate) fn to_avcc(stream: &[u8]) -> Vec<u8> {
    let mut out = Vec::with_capacity(stream.len());
    for unit in nal_units(stream) {
        out.extend_from_slice(&(unit.len() as u32).to_be_bytes());
        out.extend_from_slice(unit);
    }
    out
}

/// The sequence and picture parameter sets, which describe the stream.
pub(crate) fn parameter_sets(stream: &[u8]) -> Option<(Vec<u8>, Vec<u8>)> {
    let units = nal_units(stream);
    let kind = |unit: &[u8]| unit.first().map(|first| first & 0x1f);
    let sps = units.iter().find(|unit| kind(unit) == Some(7))?;
    let pps = units.iter().find(|unit| kind(unit) == Some(8))?;
    Some((sps.to_vec(), pps.to_vec()))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_four_byte_start_code_does_not_leak_into_the_unit_before_it() {
        let stream = [0, 0, 0, 1, 0x67, 0xaa, 0, 0, 0, 1, 0x68, 0xbb];
        let units = nal_units(&stream);
        assert_eq!(units.len(), 2);
        assert_eq!(units[0], &[0x67, 0xaa]);
        assert_eq!(units[1], &[0x68, 0xbb]);
    }

    #[test]
    fn three_and_four_byte_start_codes_both_split() {
        let stream = [0, 0, 1, 0x67, 0x11, 0, 0, 0, 1, 0x65, 0x22, 0x33];
        let units = nal_units(&stream);
        assert_eq!(units.len(), 2);
        assert_eq!(units[0], &[0x67, 0x11]);
        assert_eq!(units[1], &[0x65, 0x22, 0x33]);
    }

    #[test]
    fn avcc_prefixes_every_unit_with_its_length() {
        let stream = [0, 0, 0, 1, 0x65, 0x01, 0x02];
        assert_eq!(to_avcc(&stream), vec![0, 0, 0, 3, 0x65, 0x01, 0x02]);
    }

    #[test]
    fn the_parameter_sets_are_found_by_nal_type() {
        let stream = [0, 0, 0, 1, 0x67, 0xaa, 0, 0, 0, 1, 0x68, 0xbb, 0, 0, 0, 1, 0x65, 0xcc];
        let (sps, pps) = parameter_sets(&stream).expect("both sets are present");
        assert_eq!(sps, vec![0x67, 0xaa]);
        assert_eq!(pps, vec![0x68, 0xbb]);
    }

    #[test]
    fn a_stream_without_parameter_sets_reports_none() {
        let stream = [0, 0, 0, 1, 0x65, 0x01];
        assert!(parameter_sets(&stream).is_none());
    }

    #[test]
    fn an_empty_stream_yields_nothing_rather_than_panicking() {
        assert!(nal_units(&[]).is_empty());
        assert!(to_avcc(&[]).is_empty());
        assert!(parameter_sets(&[]).is_none());
    }

    /// An encoder that was not asked for a global header writes the parameter
    /// sets in front of the first keyframe instead, which is where they are
    /// read from when the header has none.
    #[test]
    fn the_parameter_sets_are_found_in_front_of_a_keyframe() {
        let packet = [
            0, 0, 0, 1, 0x67, 0x42, 0xc0, 0x1e, // a sequence set
            0, 0, 0, 1, 0x68, 0xce, 0x3c, 0x80, // a picture set
            0, 0, 0, 1, 0x65, 0x88, 0x84, 0x00, // the keyframe itself
        ];
        let (sps, pps) = parameter_sets(&packet).expect("both sets are in the packet");
        assert_eq!(sps, [0x67, 0x42, 0xc0, 0x1e]);
        assert_eq!(pps, [0x68, 0xce, 0x3c, 0x80]);
    }
}
