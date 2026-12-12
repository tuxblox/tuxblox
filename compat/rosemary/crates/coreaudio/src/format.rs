use std::ffi::c_void;

use crate::status::{PARAM_ERROR, SUCCESS};
use crate::stream::Format;

/// `kAudioFormatUnknownFormatError`, `'!fmt'`.
const UNKNOWN_FORMAT: i32 = i32::from_be_bytes(*b"!fmt");

const fn fourcc(s: &[u8; 4]) -> u32 {
    u32::from_be_bytes(*s)
}

/// `kAudioFormatProperty_FormatInfo`: complete a partly filled description.
const FORMAT_INFO: u32 = fourcc(b"fmti");

/// `kAudioFormatLinearPCM`.
const LINEAR_PCM: u32 = fourcc(b"lpcm");

/// `kAudioFormatMPEG4AAC`.
const AAC: u32 = fourcc(b"aac ");

/// An AAC-LC packet is 1024 samples a channel.
const AAC_FRAME: u32 = 1024;

/// `AudioFormatInfo`: the description to complete, and the magic cookie to
/// read what it leaves out from.
#[repr(C)]
#[derive(Clone, Copy)]
struct FormatInfo {
    format: Format,
    magic_cookie: *const u8,
    magic_cookie_size: u32,
}

/// The sampling frequencies an AudioSpecificConfig's index names.
const FREQUENCIES: [f64; 13] = [
    96000.0, 88200.0, 64000.0, 48000.0, 44100.0, 32000.0, 24000.0, 22050.0, 16000.0, 12000.0,
    11025.0, 8000.0, 7350.0,
];

/// `kAudioFormatFlagIsNonInterleaved`.
const NON_INTERLEAVED: u32 = 1 << 5;

/// Fill in what a caller left at zero.
///
/// The rules are the header's: one frame per packet for PCM, and a frame is
/// every channel's sample side by side - except for a non-interleaved format,
/// where `mBytesPerFrame` counts one channel only.
fn completed(mut format: Format) -> Option<Format> {
    if format.format_id == AAC {
        return completed_aac(format, None);
    }
    if format.format_id != LINEAR_PCM || format.bits_per_channel == 0 {
        return None;
    }
    if format.channels_per_frame == 0 {
        return None;
    }
    if format.frames_per_packet == 0 {
        format.frames_per_packet = 1;
    }
    let per_channel = format.bits_per_channel.div_ceil(8);
    if format.bytes_per_frame == 0 {
        format.bytes_per_frame = match format.format_flags & NON_INTERLEAVED != 0 {
            true => per_channel,
            false => per_channel * format.channels_per_frame,
        };
    }
    if format.bytes_per_packet == 0 {
        format.bytes_per_packet = format.bytes_per_frame * format.frames_per_packet;
    }
    Some(format)
}

/// Complete a compressed description, which has no arithmetic to do: a packet
/// is a fixed number of frames and its size varies, so the byte counts are
/// zero. The rate and the channel count come from the magic cookie when the
/// caller left them out.
fn completed_aac(mut format: Format, config: Option<&[u8]>) -> Option<Format> {
    if format.sample_rate <= 0.0 || format.channels_per_frame == 0 {
        let (rate, channels) = config.and_then(audio_specific_config)?;
        if format.sample_rate <= 0.0 {
            format.sample_rate = rate;
        }
        if format.channels_per_frame == 0 {
            format.channels_per_frame = channels;
        }
    }
    format.frames_per_packet = match format.frames_per_packet {
        0 => AAC_FRAME,
        frames => frames,
    };
    format.bytes_per_packet = 0;
    format.bytes_per_frame = 0;
    format.bits_per_channel = 0;
    Some(format)
}

/// The AudioSpecificConfig inside a magic cookie, or the cookie itself when it
/// is the bare config rather than the MPEG-4 descriptors wrapping one.
pub(crate) fn config_in(cookie: &[u8]) -> &[u8] {
    descriptor(cookie, 0x05).unwrap_or(cookie)
}

/// The rate and channel count an AudioSpecificConfig names, read out of the
/// MPEG-4 descriptors a magic cookie wraps it in.
fn audio_specific_config(cookie: &[u8]) -> Option<(f64, u32)> {
    let config = config_in(cookie);
    if config.len() < 2 {
        return None;
    }
    let bits = u16::from_be_bytes([config[0], config[1]]);
    let frequency = ((bits >> 7) & 0xf) as usize;
    let channels = ((bits >> 3) & 0xf) as u32;
    // An explicit rate follows instead, which this does not read.
    let rate = *FREQUENCIES.get(frequency)?;
    (channels > 0).then_some((rate, channels))
}

/// The payload of the first descriptor with this tag, searched one level into
/// every descriptor that holds others.
fn descriptor(bytes: &[u8], tag: u8) -> Option<&[u8]> {
    let mut at = 0usize;
    while at + 1 < bytes.len() {
        let found = bytes[at];
        let mut length = 0usize;
        let mut read = at + 1;
        loop {
            let byte = *bytes.get(read)?;
            read += 1;
            length = (length << 7) | (byte & 0x7f) as usize;
            if byte & 0x80 == 0 || read - at > 5 {
                break;
            }
        }
        let body = bytes.get(read..read + length)?;
        if found == tag {
            return Some(body);
        }
        // An ES_Descriptor carries three bytes of its own before the rest.
        let nested = match found {
            0x03 => body.get(3..),
            0x04 => body.get(13..),
            _ => None,
        };
        if let Some(inner) = nested
            && let Some(found) = descriptor(inner, tag)
        {
            return Some(found);
        }
        at = read + length;
    }
    None
}

/// `OSStatus AudioFormatGetProperty(AudioFormatPropertyID, UInt32, const void *,
/// UInt32 *, void *)`
///
/// # Safety
///
/// `specifier` must be readable for `specifier_size` bytes, `size` a writable
/// `UInt32`, and `data` null or writable for `*size` bytes.
pub unsafe extern "C" fn AudioFormatGetProperty(
    property: u32,
    specifier_size: u32,
    specifier: *const c_void,
    size: *mut u32,
    data: *mut c_void,
) -> i32 {
    if size.is_null() {
        return PARAM_ERROR;
    }
    if property != FORMAT_INFO {
        unsafe { *size = 0 };
        return UNKNOWN_FORMAT;
    }
    // The specifier is one of three things, and which one is only knowable
    // from its size: a whole `AudioFormatInfo`, a description on its own, or
    // the magic cookie, with the description to complete in `data`.
    // SAFETY: the caller says `size` is readable.
    let room = unsafe { *size } as usize;
    let specified = !specifier.is_null() && specifier_size > 0;
    let holds_description = room >= size_of::<Format>() && !data.is_null();
    let (source, cookie) = if specified && specifier_size as usize >= size_of::<FormatInfo>() {
        // SAFETY: readable for a whole `AudioFormatInfo`, as checked.
        let info = unsafe { *(specifier as *const FormatInfo) };
        let carried = (!info.magic_cookie.is_null() && info.magic_cookie_size > 0).then(|| {
            // SAFETY: the caller says the cookie is readable for its own size.
            unsafe { std::slice::from_raw_parts(info.magic_cookie, info.magic_cookie_size as usize) }
        });
        (specifier as *const Format, carried)
    } else if specified && specifier_size as usize >= size_of::<Format>() {
        (specifier as *const Format, None)
    } else if specified && holds_description {
        // SAFETY: the caller says the specifier is readable for its own size.
        let carried =
            unsafe { std::slice::from_raw_parts(specifier.cast::<u8>(), specifier_size as usize) };
        (data as *const Format, Some(carried))
    } else if holds_description {
        (data as *const Format, None)
    } else {
        unsafe { *size = 0 };
        return PARAM_ERROR;
    };
    // SAFETY: every branch above checked its source is readable for a whole
    // description.
    let asked = unsafe { *source };
    crate::trace::say(
        format_args!(
            "AudioFormatGetProperty 'fmti' {} {}Hz {}ch specifier {specifier_size} cookie {}",
            crate::trace::code(asked.format_id),
            asked.sample_rate,
            asked.channels_per_frame,
            cookie.map_or(0, |c| c.len())
        ),
        SUCCESS,
    );
    // shortcut: a cookie beside a description with no codec in it can only be
    // the AAC one, since that is the only codec here. Name the codec when one
    // more arrives.
    let compressed = asked.format_id == AAC || (cookie.is_some() && asked.format_id == 0);
    let completed = match compressed {
        true => completed_aac(
            Format {
                format_id: AAC,
                ..asked
            },
            cookie,
        ),
        false => completed(asked),
    };
    let Some(format) = completed else {
        unsafe { *size = 0 };
        return UNKNOWN_FORMAT;
    };
    if data.is_null() {
        unsafe { *size = size_of::<Format>() as u32 };
        return SUCCESS;
    }
    // SAFETY: the caller says `data` is writable for `*size` bytes, which was
    // checked to be at least a whole description.
    unsafe {
        if (*size as usize) < size_of::<Format>() {
            *size = 0;
            return PARAM_ERROR;
        }
        *(data as *mut Format) = format;
        *size = size_of::<Format>() as u32;
    }
    SUCCESS
}

#[cfg(test)]
mod tests {
    use super::*;

    /// The case every caller uses: a rate, a channel count and a sample width,
    /// with the three derived fields left at zero.
    #[test]
    fn the_derived_fields_are_filled_in() {
        let sparse = Format {
            sample_rate: 44100.0,
            format_id: LINEAR_PCM,
            format_flags: 1,
            bits_per_channel: 32,
            channels_per_frame: 2,
            bytes_per_frame: 0,
            bytes_per_packet: 0,
            frames_per_packet: 0,
            reserved: 0,
        };
        let full = completed(sparse).expect("linear PCM completes");
        assert_eq!(full.frames_per_packet, 1);
        assert_eq!(full.bytes_per_frame, 8, "two channels of four bytes");
        assert_eq!(full.bytes_per_packet, 8);
    }

    /// A non-interleaved frame is *one* channel wide, which is the rule in the
    /// header that is easiest to get backwards.
    #[test]
    fn a_non_interleaved_frame_is_one_channel() {
        let planar = Format {
            format_flags: 1 | NON_INTERLEAVED,
            bytes_per_frame: 0,
            bytes_per_packet: 0,
            ..Format::default()
        };
        assert_eq!(completed(planar).unwrap().bytes_per_frame, 4);
    }

    /// The byte counts a variable-size packet cannot have, and the frame count
    /// it always has.
    #[test]
    fn a_compressed_packet_has_no_byte_counts() {
        let aac = Format {
            sample_rate: 44100.0,
            format_id: AAC,
            channels_per_frame: 2,
            bytes_per_packet: 7,
            bytes_per_frame: 7,
            bits_per_channel: 16,
            frames_per_packet: 0,
            ..Format::default()
        };
        let full = completed(aac).expect("AAC completes");
        assert_eq!(full.frames_per_packet, 1024);
        assert_eq!(full.bytes_per_packet, 0, "a packet's size varies");
        assert_eq!(full.bytes_per_frame, 0);
        assert_eq!(full.bits_per_channel, 0, "there are no samples to size");
        assert_eq!(full.sample_rate, 44100.0);
    }

    /// The case the recorder hits: a format id and nothing else, with the rate
    /// and the channel count only in the magic cookie.
    #[test]
    fn a_bare_compressed_format_reads_the_magic_cookie() {
        let cookie = avcodec::magic_cookie(&[0x12, 0x10], 128_000).expect("a cookie");
        let sparse = Format {
            sample_rate: 0.0,
            format_id: AAC,
            channels_per_frame: 0,
            frames_per_packet: 0,
            ..Format::default()
        };
        let full = completed_aac(sparse, Some(&cookie)).expect("the cookie says what it is");
        assert_eq!(full.sample_rate, 44100.0);
        assert_eq!(full.channels_per_frame, 2);
        assert_eq!(full.frames_per_packet, 1024);
    }

    /// Without a cookie there is nothing to complete it from, and guessing
    /// 44.1 kHz stereo would write a wrong rate into the caller's file.
    #[test]
    fn a_bare_compressed_format_without_a_cookie_is_refused() {
        let sparse = Format {
            sample_rate: 0.0,
            format_id: AAC,
            channels_per_frame: 0,
            ..Format::default()
        };
        assert!(completed_aac(sparse, None).is_none());
    }

    #[test]
    fn the_config_is_found_inside_the_descriptors_and_on_its_own() {
        let cookie = avcodec::magic_cookie(&[0x11, 0x90], 64_000).expect("a cookie");
        assert_eq!(descriptor(&cookie, 0x05), Some(&[0x11u8, 0x90][..]));
        // 48 kHz, stereo, read straight out of a bare config.
        assert_eq!(audio_specific_config(&[0x11, 0x90]), Some((48000.0, 2)));
        assert_eq!(audio_specific_config(&cookie), Some((48000.0, 2)));
    }

    /// An index the table has no rate for is refused rather than wrapped round
    /// to the first one.
    #[test]
    fn an_unknown_frequency_index_is_refused() {
        assert!(audio_specific_config(&[0x17, 0x90]).is_none());
    }

    /// The call a recorder makes: the magic cookie as the specifier, and the
    /// description to complete in `data`. A cookie is shorter than a
    /// description, so reading the specifier as one refuses the call.
    #[test]
    fn the_specifier_may_be_the_magic_cookie_itself() {
        let cookie = avcodec::magic_cookie(&[0x12, 0x10], 128_000).expect("a cookie");
        assert!(cookie.len() < size_of::<Format>(), "shorter than a description");
        let mut description = Format {
            sample_rate: 0.0,
            format_id: AAC,
            format_flags: 0,
            bytes_per_packet: 0,
            frames_per_packet: 0,
            bytes_per_frame: 0,
            channels_per_frame: 0,
            bits_per_channel: 0,
            reserved: 0,
        };
        let mut size = size_of::<Format>() as u32;
        // SAFETY: every pointer is to a live local of the stated size.
        let status = unsafe {
            AudioFormatGetProperty(
                FORMAT_INFO,
                cookie.len() as u32,
                cookie.as_ptr().cast(),
                &mut size,
                (&raw mut description).cast(),
            )
        };
        assert_eq!(status, SUCCESS, "the cookie says everything it needs");
        assert_eq!(size, size_of::<Format>() as u32);
        assert_eq!(description.sample_rate, 44100.0);
        assert_eq!(description.channels_per_frame, 2);
        assert_eq!(description.frames_per_packet, 1024);
    }

    /// A caller that names no codec at all still gets one, because a cookie
    /// only ever describes the one encoder here.
    #[test]
    fn a_cookie_names_the_codec_the_caller_left_out() {
        let cookie = avcodec::magic_cookie(&[0x12, 0x10], 128_000).expect("a cookie");
        let mut description = Format {
            sample_rate: 0.0,
            format_id: 0,
            format_flags: 0,
            bytes_per_packet: 0,
            frames_per_packet: 0,
            bytes_per_frame: 0,
            channels_per_frame: 0,
            bits_per_channel: 0,
            reserved: 0,
        };
        let mut size = size_of::<Format>() as u32;
        // SAFETY: as above.
        let status = unsafe {
            AudioFormatGetProperty(
                FORMAT_INFO,
                cookie.len() as u32,
                cookie.as_ptr().cast(),
                &mut size,
                (&raw mut description).cast(),
            )
        };
        assert_eq!(status, SUCCESS);
        assert_eq!(description.format_id, AAC);
        assert_eq!(description.sample_rate, 44100.0);
    }

    /// The PCM path is untouched: a description in the specifier and no cookie.
    #[test]
    fn a_description_in_the_specifier_still_completes() {
        let sparse = Format {
            sample_rate: 48000.0,
            format_id: LINEAR_PCM,
            format_flags: 1,
            bits_per_channel: 32,
            channels_per_frame: 2,
            bytes_per_frame: 0,
            bytes_per_packet: 0,
            frames_per_packet: 0,
            reserved: 0,
        };
        let mut out = Format::default();
        let mut size = size_of::<Format>() as u32;
        // SAFETY: as above.
        let status = unsafe {
            AudioFormatGetProperty(
                FORMAT_INFO,
                size_of::<Format>() as u32,
                (&raw const sparse).cast(),
                &mut size,
                (&raw mut out).cast(),
            )
        };
        assert_eq!(status, SUCCESS);
        assert_eq!(out.bytes_per_frame, 8);
        assert_eq!(out.frames_per_packet, 1);
    }
}
