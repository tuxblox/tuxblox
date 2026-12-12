//! The layer's ffmpeg encoders, for the recorder.
//!
//! Every call crosses a C shim, so no Rust type here mirrors an ffmpeg
//! struct: a layout change cannot become silent memory corruption. The
//! libraries are opened at run time, so a runtime without them simply has
//! no recorder.

use std::ffi::c_void;

unsafe extern "C" {
    fn tbx_av_available() -> i32;
    fn tbx_enc_open_h264(width: i32, height: i32, bitrate: i64, gop: i32) -> *mut c_void;
    fn tbx_enc_open_aac(sample_rate: i32, channels: i32, bitrate: i64) -> *mut c_void;
    fn tbx_enc_close(encoder: *mut c_void);
    fn tbx_enc_send_video(encoder: *mut c_void, bgra: *const u8, stride: i32, pts: i64) -> i32;
    fn tbx_enc_send_audio(
        encoder: *mut c_void,
        planar: *const u8,
        channels: i32,
        samples: i32,
        pts: i64,
    ) -> i32;
    fn tbx_enc_frame_size(encoder: *mut c_void) -> i32;
    fn tbx_dec_open_aac(
        config: *const u8,
        config_size: i32,
        sample_rate: i32,
        channels: i32,
    ) -> *mut c_void;
    fn tbx_dec_send(decoder: *mut c_void, data: *const u8, size: i32, pts: i64) -> i32;
    fn tbx_dec_receive(
        decoder: *mut c_void,
        out: *mut *const f32,
        samples: *mut i32,
        channels: *mut i32,
    ) -> i32;
    fn tbx_dec_close(decoder: *mut c_void);
    fn tbx_enc_flush(encoder: *mut c_void) -> i32;
    fn tbx_enc_receive(
        encoder: *mut c_void,
        data: *mut *const u8,
        size: *mut i32,
        pts: *mut i64,
        keyframe: *mut i32,
    ) -> i32;
    fn tbx_enc_extradata(encoder: *mut c_void, data: *mut *const u8, size: *mut i32) -> i32;
}

/// Whether the encoders can be used at all on this installation.
pub fn available() -> bool {
    // SAFETY: the shim takes no arguments and only reports a flag.
    unsafe { tbx_av_available() != 0 }
}

pub struct Encoder {
    raw: *mut c_void,
}

// SAFETY: the shim keeps no shared state, and an encoder is used by one
// thread at a time behind the session that owns it.
unsafe impl Send for Encoder {}

pub struct Packet<'a> {
    pub data: &'a [u8],
    pub pts: i64,
    pub keyframe: bool,
}

pub fn open_h264(width: u32, height: u32, bitrate: i64, keyframe_interval: i32) -> Option<Encoder> {
    let (width, height) = (i32::try_from(width).ok()?, i32::try_from(height).ok()?);
    // SAFETY: plain scalars; the shim reports failure as a null pointer.
    let raw = unsafe { tbx_enc_open_h264(width, height, bitrate, keyframe_interval) };
    (!raw.is_null()).then_some(Encoder { raw })
}

pub fn open_aac(sample_rate: i32, channels: i32, bitrate: i64) -> Option<Encoder> {
    // SAFETY: as above.
    let raw = unsafe { tbx_enc_open_aac(sample_rate, channels, bitrate) };
    (!raw.is_null()).then_some(Encoder { raw })
}

impl Encoder {
    /// Hand one frame over, as the capture buffer holds it.
    pub fn send_video(&mut self, bgra: &[u8], stride: usize, pts: i64) -> bool {
        let Ok(stride) = i32::try_from(stride) else {
            return false;
        };
        // SAFETY: the slice outlives the call, and the shim copies what it keeps.
        unsafe { tbx_enc_send_video(self.raw, bgra.as_ptr(), stride, pts) >= 0 }
    }

    /// Samples per channel one packet holds, which the caller must hand over
    /// exactly: this encoder has no variable frame size.
    pub fn frame_size(&self) -> usize {
        // SAFETY: a live encoder this object owns.
        unsafe { tbx_enc_frame_size(self.raw) }.max(0) as usize
    }

    /// `planar` is every channel's samples one after the other.
    pub fn send_audio(&mut self, planar: &[f32], channels: usize, pts: i64) -> bool {
        if channels == 0 || planar.len() % channels != 0 {
            return false;
        }
        let (Ok(channels), Ok(samples)) = (
            i32::try_from(channels),
            i32::try_from(planar.len() / channels),
        ) else {
            return false;
        };
        // SAFETY: the slice outlives the call, and holds `channels * samples`
        // floats, which is what the shim reads.
        unsafe { tbx_enc_send_audio(self.raw, planar.as_ptr().cast(), channels, samples, pts) >= 0 }
    }

    /// Tell the encoder no more frames are coming, so it drains.
    pub fn flush(&mut self) {
        // SAFETY: a live encoder this object owns.
        unsafe { tbx_enc_flush(self.raw) };
    }

    pub fn receive(&mut self) -> Option<Packet<'_>> {
        let mut data = std::ptr::null();
        let (mut size, mut pts, mut keyframe) = (0i32, 0i64, 0i32);
        // SAFETY: every out-parameter is written before the shim reports success.
        let rc = unsafe { tbx_enc_receive(self.raw, &mut data, &mut size, &mut pts, &mut keyframe) };
        if rc < 0 || data.is_null() || size <= 0 {
            return None;
        }
        Some(Packet {
            // SAFETY: owned by the encoder's packet until the next receive.
            data: unsafe { std::slice::from_raw_parts(data, size as usize) },
            pts,
            keyframe: keyframe != 0,
        })
    }

    /// The codec's own header bytes, which the guest stores in its container.
    pub fn extradata(&self) -> Option<&[u8]> {
        let mut data = std::ptr::null();
        let mut size = 0i32;
        // SAFETY: both are written before the shim reports success.
        let rc = unsafe { tbx_enc_extradata(self.raw, &mut data, &mut size) };
        if rc < 0 || data.is_null() || size <= 0 {
            return None;
        }
        // SAFETY: owned by the encoder and stable for its lifetime.
        Some(unsafe { std::slice::from_raw_parts(data, size as usize) })
    }
}

pub struct Decoder {
    raw: *mut c_void,
}

// SAFETY: as [`Encoder`]: the shim keeps no shared state.
unsafe impl Send for Decoder {}

/// `config` is the AudioSpecificConfig, without which a raw AAC stream says
/// nothing about its own shape.
pub fn open_aac_decoder(config: &[u8], sample_rate: i32, channels: i32) -> Option<Decoder> {
    // SAFETY: the slice outlives the call, and the shim copies what it keeps.
    let raw = unsafe {
        tbx_dec_open_aac(
            config.as_ptr(),
            i32::try_from(config.len()).ok()?,
            sample_rate,
            channels,
        )
    };
    (!raw.is_null()).then_some(Decoder { raw })
}

impl Decoder {
    pub fn send(&mut self, packet: &[u8], pts: i64) -> bool {
        let Ok(size) = i32::try_from(packet.len()) else {
            return false;
        };
        // SAFETY: the slice outlives the call.
        unsafe { tbx_dec_send(self.raw, packet.as_ptr(), size, pts) >= 0 }
    }

    /// The samples of one decoded frame, interleaved, and how many channels
    /// they are spread over.
    pub fn receive(&mut self) -> Option<(&[f32], usize)> {
        let mut out = std::ptr::null();
        let (mut samples, mut channels) = (0i32, 0i32);
        // SAFETY: every out-parameter is written before the shim reports
        // success.
        let rc = unsafe { tbx_dec_receive(self.raw, &mut out, &mut samples, &mut channels) };
        if rc < 0 || out.is_null() || samples <= 0 || channels <= 0 {
            return None;
        }
        let (samples, channels) = (samples as usize, channels as usize);
        // SAFETY: owned by the decoder until the next receive.
        let frame = unsafe { std::slice::from_raw_parts(out, samples * channels) };
        Some((frame, channels))
    }
}

impl Drop for Decoder {
    fn drop(&mut self) {
        // SAFETY: made by this module and freed once.
        unsafe { tbx_dec_close(self.raw) };
    }
}

/// The AudioSpecificConfig for AAC-LC at this rate and channel count, for a
/// decoder whose caller has not handed over a magic cookie.
pub fn audio_specific_config(sample_rate: i32, channels: i32) -> Option<[u8; 2]> {
    const RATES: [i32; 13] = [
        96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350,
    ];
    let index = RATES.iter().position(|rate| *rate == sample_rate)? as u16;
    if !(1..=7).contains(&channels) {
        return None;
    }
    // Object type 2 (AAC-LC), then the rate, then the channel configuration.
    let bits = (2u16 << 11) | (index << 7) | ((channels as u16) << 3);
    Some(bits.to_be_bytes())
}

/// The `kAudioConverterCompressionMagicCookie` a muxer copies into the audio
/// track: the MPEG-4 descriptors wrapping the config the encoder reports.
///
/// Every length uses the four-byte expanded form CoreAudio itself emits,
/// because a parser written against Apple's output expects it.
pub fn magic_cookie(config: &[u8], bitrate: i64) -> Option<Vec<u8>> {
    let configuration = 18 + config.len();
    let stream = 14 + configuration;
    if config.is_empty() || stream > 127 {
        return None;
    }
    let bitrate = u32::try_from(bitrate.max(0)).unwrap_or(u32::MAX);
    let mut cookie = Vec::with_capacity(5 + stream);
    cookie.extend_from_slice(&[0x03, 0x80, 0x80, 0x80, stream as u8]);
    cookie.extend_from_slice(&[0x00, 0x00, 0x00]);
    cookie.extend_from_slice(&[0x04, 0x80, 0x80, 0x80, configuration as u8]);
    cookie.extend_from_slice(&[0x40, 0x15]);
    cookie.extend_from_slice(&[0x00, 0x00, 0x00]);
    cookie.extend_from_slice(&bitrate.to_be_bytes());
    cookie.extend_from_slice(&bitrate.to_be_bytes());
    cookie.extend_from_slice(&[0x05, 0x80, 0x80, 0x80, config.len() as u8]);
    cookie.extend_from_slice(config);
    cookie.extend_from_slice(&[0x06, 0x80, 0x80, 0x80, 0x01, 0x02]);
    Some(cookie)
}

impl Drop for Encoder {
    fn drop(&mut self) {
        // SAFETY: made by this module and freed once.
        unsafe { tbx_enc_close(self.raw) };
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// The shim must answer rather than fault when ffmpeg is not installed,
    /// because that is the ordinary state of a machine with no recorder.
    #[test]
    fn asking_whether_encoders_exist_never_faults() {
        let _ = available();
    }

    #[test]
    fn opening_without_ffmpeg_declines_instead_of_faulting() {
        if available() {
            return;
        }
        assert!(open_h264(992, 656, 6_969_818, 180).is_none());
        assert!(open_aac(44100, 2, 128_000).is_none());
    }

    /// The two-byte AudioSpecificConfig for AAC-LC, 44.1 kHz, stereo.
    const ASC: [u8; 2] = [0x12, 0x10];

    #[test]
    fn the_magic_cookie_wraps_the_config_in_the_descriptors_a_muxer_reads() {
        let cookie = magic_cookie(&ASC, 128_000).expect("a short config fits");
        assert_eq!(cookie[0], 0x03, "an ES_Descriptor comes first");
        assert_eq!(&cookie[1..5], &[0x80, 0x80, 0x80, 34]);
        assert_eq!(cookie[8], 0x04, "then the decoder configuration");
        assert_eq!(&cookie[9..13], &[0x80, 0x80, 0x80, 20]);
        assert_eq!(cookie[13], 0x40, "MPEG-4 audio");
        assert_eq!(cookie[14], 0x15, "an audio stream, not upstream");
        assert_eq!(
            &cookie[18..22],
            &128_000u32.to_be_bytes(),
            "the bitrate it was opened with"
        );
        assert_eq!(cookie[26], 0x05, "then the configuration itself");
        assert_eq!(&cookie[27..31], &[0x80, 0x80, 0x80, 2]);
        assert_eq!(&cookie[31..33], &ASC);
        assert_eq!(&cookie[33..], &[0x06, 0x80, 0x80, 0x80, 0x01, 0x02]);
        assert_eq!(cookie.len(), 39);
    }

    /// Every length is written in the one-byte form, so a config that would
    /// not fit is refused rather than described by a wrong length.
    #[test]
    fn a_config_too_long_to_describe_is_refused() {
        assert!(magic_cookie(&[0; 200], 128_000).is_none());
    }

    #[test]
    fn an_empty_config_has_no_cookie() {
        assert!(magic_cookie(&[], 128_000).is_none());
    }

    /// The config a decoder is given when its caller hands over no cookie must
    /// say the same thing the encoder's own does.
    #[test]
    fn a_built_config_matches_the_one_an_encoder_reports() {
        assert_eq!(audio_specific_config(44100, 2), Some(ASC));
        assert_eq!(audio_specific_config(48000, 2), Some([0x11, 0x90]));
        assert_eq!(audio_specific_config(48000, 1), Some([0x11, 0x88]));
    }

    #[test]
    fn a_rate_aac_cannot_name_has_no_config() {
        assert!(audio_specific_config(44101, 2).is_none());
        assert!(audio_specific_config(44100, 0).is_none());
    }
}
