use std::ffi::c_void;
use std::sync::{Arc, Mutex};

use crate::render::{AudioBufferList, MAX_BUFFERS};
use crate::status::{PARAM_ERROR, SUCCESS};
use crate::stream::{Format, sdl_spec};

/// `kAudioConverterErr_FormatNotSupported`, `'fmt?'`.
const FORMAT_NOT_SUPPORTED: i32 = i32::from_be_bytes(*b"fmt?");
/// `kAudioConverterErr_PropertyNotSupported`, `'prop'`.
const PROPERTY_NOT_SUPPORTED: i32 = i32::from_be_bytes(*b"prop");
/// `kAudioConverterErr_UnspecifiedError`, `'what'`.
const UNSPECIFIED: i32 = i32::from_be_bytes(*b"what");

const fn fourcc(s: &[u8; 4]) -> u32 {
    u32::from_be_bytes(*s)
}

/// `kAudioFormatMPEG4AAC`.
const AAC: u32 = fourcc(b"aac ");

/// One AAC frame holds 1024 samples per channel, which is what the encoder
/// asks for when it reports no frame size of its own.
const AAC_FRAME: usize = 1024;

/// `AudioStreamPacketDescription`. Sixteen bytes, and the layout is ABI.
#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct PacketDescription {
    start_offset: i64,
    variable_frames_in_packet: u32,
    data_byte_size: u32,
}

const _: () = assert!(size_of::<PacketDescription>() == 16);

/// The `AudioConverterPropertyID`s this answers.
mod property {
    use super::fourcc;
    pub const CURRENT_INPUT_FORMAT: u32 = fourcc(b"ciff");
    pub const CURRENT_OUTPUT_FORMAT: u32 = fourcc(b"cofm");
    /// `kAudioConverterPropertyMaximumOutputPacketSize`.
    pub const MAXIMUM_OUTPUT_PACKET_SIZE: u32 = fourcc(b"xops");
    /// `kAudioConverterCompressionMagicCookie`: the AudioSpecificConfig a
    /// muxer writes into the file's audio track.
    pub const COMPRESSION_MAGIC_COOKIE: u32 = fourcc(b"cmgc");
    /// `kAudioConverterPropertyCalculateInputBufferSize`.
    pub const CALCULATE_INPUT_BUFFER_SIZE: u32 = fourcc(b"cibs");
    /// `kAudioConverterPropertyCalculateOutputBufferSize`.
    pub const CALCULATE_OUTPUT_BUFFER_SIZE: u32 = fourcc(b"cobs");
    /// `kAudioConverterSampleRateConverterQuality`, which SDL has no dial for.
    pub const SAMPLE_RATE_CONVERTER_QUALITY: u32 = fourcc(b"srcq");
    /// `kAudioConverterEncodeBitRate`, which a recorder sets before encoding.
    pub const ENCODE_BIT_RATE: u32 = fourcc(b"brat");
    /// `kAudioConverterDecompressionMagicCookie`: the config a caller hands
    /// over for the stream it is about to decode.
    pub const DECOMPRESSION_MAGIC_COOKIE: u32 = fourcc(b"dmgc");
    /// `kAudioConverterPrimeMethod` and `kAudioConverterPrimeInfo`, which only
    /// matter to a caller splicing its output.
    pub const PRIME_METHOD: u32 = fourcc(b"prmm");
    pub const PRIME_INFO: u32 = fourcc(b"prim");
}

/// An AAC encoder behind a converter, fed through the same SDL stream that
/// resamples for the PCM path.
struct Aac {
    encoder: avcodec::Encoder,
    cookie: Vec<u8>,
    rate: f64,
    bitrate: i64,
    channels: usize,
    /// Samples the encoder wants per packet, which it takes no fewer of.
    frame: usize,
    /// Float samples waiting for a whole frame, interleaved as SDL gives them.
    waiting: Vec<f32>,
    /// Encoded packets not handed back yet, oldest first.
    done: std::collections::VecDeque<Vec<u8>>,
    /// Samples handed to the encoder so far, which is its timestamp.
    sent: i64,
    /// Whether the input has run out and the encoder has been told so.
    drained: bool,
}

struct Converter {
    source: Format,
    destination: Format,
    /// SDL's converting stream, attached to no device.
    stream: sdl3::AudioStream,
    /// The bytes the input callback last handed over, kept alive until the next
    /// call: Apple's contract lets a caller point `mData` at storage it reuses
    /// only after the *next* invocation, and SDL has already copied by then.
    held: Vec<u8>,
    /// Converted frames on their way out, interleaved as SDL produces them.
    /// Kept on the converter rather than allocated per call, because every one
    /// of those calls is on an audio thread.
    scratch: Vec<u8>,
    /// Set when the destination is AAC rather than linear PCM.
    aac: Option<Aac>,
    /// Set when the *source* is AAC, which is the decoding direction.
    decode: Option<Decode>,
}

/// An AAC decoder in front of the resampler the PCM path already uses.
struct Decode {
    decoder: avcodec::Decoder,
    rate: i32,
    channels: i32,
}

// SAFETY: `stream` is SDL's own handle, used only through `sdl3::audio`, and it
// is behind the mutex below.
unsafe impl Send for Converter {}

static CONVERTERS: Mutex<Vec<(usize, Arc<Mutex<Converter>>)>> = Mutex::new(Vec::new());

fn converter_for(handle: *mut c_void) -> Option<Arc<Mutex<Converter>>> {
    CONVERTERS
        .lock()
        .unwrap_or_else(|e| e.into_inner())
        .iter()
        .find(|(h, _)| *h == handle as usize)
        .map(|(_, c)| Arc::clone(c))
}

/// `OSStatus AudioConverterNew(const AudioStreamBasicDescription *, const
/// AudioStreamBasicDescription *, AudioConverterRef *)`
///
/// # Safety
///
/// Both descriptions must be readable, and `out` null or a writable
/// pointer-sized slot.
pub unsafe extern "C" fn AudioConverterNew(
    source: *const Format,
    destination: *const Format,
    out: *mut *mut c_void,
) -> i32 {
    if out.is_null() {
        return PARAM_ERROR;
    }
    unsafe { *out = std::ptr::null_mut() };
    if source.is_null() || destination.is_null() {
        return PARAM_ERROR;
    }
    let (source, destination) = unsafe { (*source, *destination) };
    if destination.format_id == AAC {
        return new_aac(source, destination, out);
    }
    if source.format_id == AAC {
        return new_aac_decode(source, destination, out);
    }
    let (Some(from), Some(to)) = (sdl_spec(&source), sdl_spec(&destination)) else {
        return FORMAT_NOT_SUPPORTED;
    };
    let Some(stream) = sdl3::audio::create_converter(from, to) else {
        return UNSPECIFIED;
    };
    let converter = Arc::new(Mutex::new(Converter {
        source,
        destination,
        stream,
        held: Vec::new(),
        scratch: Vec::new(),
        aac: None,
        decode: None,
    }));
    unsafe { *out = remember(converter) };
    SUCCESS
}

fn remember(converter: Arc<Mutex<Converter>>) -> *mut c_void {
    let handle = Arc::as_ptr(&converter) as *mut c_void;
    CONVERTERS
        .lock()
        .unwrap_or_else(|e| e.into_inner())
        .push((handle as usize, converter));
    handle
}

/// A converter that encodes AAC, which SDL has no codec for: it resamples to
/// float at the rate the caller asked for and hands that to the encoder.
///
/// `out` is non-null and already cleared.
fn new_aac(source: Format, mut destination: Format, out: *mut *mut c_void) -> i32 {
    let Some(from) = sdl_spec(&source) else {
        eprintln!(
            "rosemary: aac: source is {} {}Hz {}ch {}bit",
            crate::trace::code(source.format_id),
            source.sample_rate,
            source.channels_per_frame,
            source.bits_per_channel
        );
        return FORMAT_NOT_SUPPORTED;
    };
    let rate = match destination.sample_rate > 0.0 {
        true => destination.sample_rate,
        false => source.sample_rate,
    };
    let channels = match destination.channels_per_frame {
        0 => source.channels_per_frame,
        channels => channels,
    };
    if channels == 0 || channels > 2 {
        eprintln!("rosemary: aac: {channels} channels");
        return FORMAT_NOT_SUPPORTED;
    }
    // 64 kbit/s a channel, which is what CoreAudio's encoder defaults to.
    let bitrate = 64_000 * i64::from(channels);
    let Some(encoder) = avcodec::open_aac(rate as i32, channels as i32, bitrate) else {
        eprintln!("rosemary: aac: no encoder at {rate}Hz {channels}ch");
        return FORMAT_NOT_SUPPORTED;
    };
    let Some(cookie) = encoder.extradata().and_then(|c| avcodec::magic_cookie(c, bitrate)) else {
        eprintln!("rosemary: aac: the encoder reported no config");
        return FORMAT_NOT_SUPPORTED;
    };
    let to = sdl3::AudioSpec {
        format: sdl3::audio::format::F32,
        channels: channels as i32,
        freq: rate as i32,
    };
    let Some(stream) = sdl3::audio::create_converter(from, to) else {
        eprintln!("rosemary: aac: no resampler to {rate}Hz {channels}ch");
        return UNSPECIFIED;
    };
    let frame = match encoder.frame_size() {
        0 => AAC_FRAME,
        frame => frame,
    };
    // The description the caller reads back has to say what it will get.
    destination.sample_rate = rate;
    destination.channels_per_frame = channels;
    destination.frames_per_packet = frame as u32;
    destination.bytes_per_packet = 0;
    destination.bytes_per_frame = 0;
    destination.bits_per_channel = 0;
    let converter = Arc::new(Mutex::new(Converter {
        source,
        destination,
        stream,
        held: Vec::new(),
        scratch: Vec::new(),
        decode: None,
        aac: Some(Aac {
            encoder,
            cookie,
            rate,
            bitrate,
            channels: channels as usize,
            frame,
            waiting: Vec::new(),
            done: std::collections::VecDeque::new(),
            sent: 0,
            drained: false,
        }),
    }));
    // SAFETY: the caller's out parameter, checked non-null before this call.
    unsafe { *out = remember(converter) };
    SUCCESS
}

/// A converter that decodes AAC, which SDL has no codec for: the decoder hands
/// float samples to the same resampler the PCM path uses.
///
/// The caller usually hands over the stream's config afterwards, through
/// `kAudioConverterDecompressionMagicCookie`; until it does, the config is the
/// one the description itself implies.
fn new_aac_decode(source: Format, destination: Format, out: *mut *mut c_void) -> i32 {
    let Some(to) = sdl_spec(&destination) else {
        eprintln!(
            "rosemary: aac: cannot decode to {} {}bit",
            crate::trace::code(destination.format_id),
            destination.bits_per_channel
        );
        return FORMAT_NOT_SUPPORTED;
    };
    let (rate, channels) = (source.sample_rate as i32, source.channels_per_frame as i32);
    let Some(config) = avcodec::audio_specific_config(rate, channels) else {
        eprintln!("rosemary: aac: cannot decode {rate}Hz {channels}ch");
        return FORMAT_NOT_SUPPORTED;
    };
    let Some(decoder) = avcodec::open_aac_decoder(&config, rate, channels) else {
        eprintln!("rosemary: aac: no decoder at {rate}Hz {channels}ch");
        return FORMAT_NOT_SUPPORTED;
    };
    let from = sdl3::AudioSpec {
        format: sdl3::audio::format::F32,
        channels,
        freq: rate,
    };
    let Some(stream) = sdl3::audio::create_converter(from, to) else {
        eprintln!("rosemary: aac: no resampler from {rate}Hz {channels}ch");
        return UNSPECIFIED;
    };
    let converter = Arc::new(Mutex::new(Converter {
        source,
        destination,
        stream,
        held: Vec::new(),
        scratch: Vec::new(),
        aac: None,
        decode: Some(Decode {
            decoder,
            rate,
            channels,
        }),
    }));
    // SAFETY: the caller's out parameter, checked non-null before this call.
    unsafe { *out = remember(converter) };
    SUCCESS
}

impl Decode {
    /// Open the decoder again with the config the caller handed over, which
    /// says more than the description alone can.
    fn adopt(&mut self, cookie: &[u8]) -> i32 {
        let config = crate::format::config_in(cookie);
        if config.is_empty() {
            return PARAM_ERROR;
        }
        match avcodec::open_aac_decoder(config, self.rate, self.channels) {
            Some(decoder) => {
                self.decoder = decoder;
                SUCCESS
            }
            None => UNSPECIFIED,
        }
    }
}

/// `OSStatus AudioConverterNewSpecific(..., UInt32, const AudioClassDescription
/// *, AudioConverterRef *)`
///
/// The class list names *which codec implementation* to use - hardware or
/// software - and there is one converter here either way, so it is ignored
/// rather than refused: a caller asking for the software AAC decoder and
/// getting linear PCM conversion is refused by the formats, one line down.
///
/// # Safety
///
/// As [`AudioConverterNew`].
pub unsafe extern "C" fn AudioConverterNewSpecific(
    source: *const Format,
    destination: *const Format,
    _class_count: u32,
    _classes: *const c_void,
    out: *mut *mut c_void,
) -> i32 {
    unsafe { AudioConverterNew(source, destination, out) }
}

/// `OSStatus AudioConverterDispose(AudioConverterRef)`
pub unsafe extern "C" fn AudioConverterDispose(handle: *mut c_void) -> i32 {
    let Some(converter) = converter_for(handle) else {
        return PARAM_ERROR;
    };
    {
        let mut converter = converter.lock().unwrap_or_else(|e| e.into_inner());
        if !converter.stream.is_null() {
            // SAFETY: a stream this crate made, with no device and so no other
            // thread inside it.
            unsafe { sdl3::audio::destroy(converter.stream) };
            converter.stream = std::ptr::null_mut();
        }
    }
    CONVERTERS
        .lock()
        .unwrap_or_else(|e| e.into_inner())
        .retain(|(h, _)| *h != handle as usize);
    SUCCESS
}

/// `OSStatus AudioConverterReset(AudioConverterRef)`: drop whatever is in
/// flight, which is what a caller does after a seek.
pub unsafe extern "C" fn AudioConverterReset(handle: *mut c_void) -> i32 {
    let Some(converter) = converter_for(handle) else {
        return PARAM_ERROR;
    };
    let mut converter = converter.lock().unwrap_or_else(|e| e.into_inner());
    // SAFETY: a stream this crate made.
    unsafe { sdl3::audio::clear(converter.stream) };
    converter.held.clear();
    SUCCESS
}

/// The bytes a property answers with, or `None` for one this converter has not
/// got.
fn property(converter: &Converter, id: u32) -> Option<Vec<u8>> {
    let bytes = |value: &[u8]| value.to_vec();
    Some(match id {
        property::CURRENT_INPUT_FORMAT => bytes(as_bytes(&converter.source)),
        property::CURRENT_OUTPUT_FORMAT => bytes(as_bytes(&converter.destination)),
        property::COMPRESSION_MAGIC_COOKIE => bytes(&converter.aac.as_ref()?.cookie),
        property::ENCODE_BIT_RATE => {
            bytes(as_bytes(&(converter.aac.as_ref()?.bitrate as u32)))
        }
        // One packet is one frame for linear PCM; an AAC frame is capped at
        // 768 bytes a channel by the standard.
        property::MAXIMUM_OUTPUT_PACKET_SIZE => match &converter.aac {
            Some(aac) => bytes(as_bytes(&((768 * aac.channels) as u32))),
            None => bytes(as_bytes(&converter.destination.bytes_per_packet)),
        },
        _ => return None,
    })
}

fn as_bytes<T: Copy>(value: &T) -> &[u8] {
    // SAFETY: `T` is a `Copy` structure and the slice borrows it for no longer
    // than the call.
    unsafe { std::slice::from_raw_parts((value as *const T).cast::<u8>(), size_of::<T>()) }
}

/// `OSStatus AudioConverterGetProperty(AudioConverterRef,
/// AudioConverterPropertyID, UInt32 *, void *)`
///
/// # Safety
///
/// `size` must be a writable `UInt32` and `data` null or writable for `*size`.
pub unsafe extern "C" fn AudioConverterGetProperty(
    handle: *mut c_void,
    id: u32,
    size: *mut u32,
    data: *mut c_void,
) -> i32 {
    let Some(converter) = converter_for(handle) else {
        return PARAM_ERROR;
    };
    if size.is_null() {
        return PARAM_ERROR;
    }
    let converter = converter.lock().unwrap_or_else(|e| e.into_inner());
    let Some(bytes) = property(&converter, id) else {
        unsafe { *size = 0 };
        crate::trace::say(
            format_args!("AudioConverterGetProperty {}", crate::trace::code(id)),
            PROPERTY_NOT_SUPPORTED,
        );
        return PROPERTY_NOT_SUPPORTED;
    };
    let capacity = unsafe { *size } as usize;
    if !data.is_null() {
        let taken = capacity.min(bytes.len());
        // SAFETY: the caller says `data` is writable for `capacity` bytes.
        unsafe { std::ptr::copy_nonoverlapping(bytes.as_ptr(), data.cast::<u8>(), taken) };
        unsafe { *size = taken as u32 };
    } else {
        unsafe { *size = bytes.len() as u32 };
    }
    SUCCESS
}

/// `OSStatus AudioConverterGetPropertyInfo(AudioConverterRef,
/// AudioConverterPropertyID, UInt32 *, Boolean *)`
///
/// # Safety
///
/// Both out-parameters must be null or writable.
pub unsafe extern "C" fn AudioConverterGetPropertyInfo(
    handle: *mut c_void,
    id: u32,
    size: *mut u32,
    writable: *mut u8,
) -> i32 {
    let Some(converter) = converter_for(handle) else {
        return PARAM_ERROR;
    };
    let converter = converter.lock().unwrap_or_else(|e| e.into_inner());
    let found = property(&converter, id);
    if !size.is_null() {
        unsafe { *size = found.as_ref().map_or(0, |b| b.len() as u32) };
    }
    if !writable.is_null() {
        // Nothing here is settable after the converter is made: the formats
        // were fixed when SDL's stream was created.
        unsafe { *writable = 0 };
    }
    match found.is_some() {
        true => SUCCESS,
        false => {
            crate::trace::say(
                format_args!("AudioConverterGetPropertyInfo {}", crate::trace::code(id)),
                PROPERTY_NOT_SUPPORTED,
            );
            PROPERTY_NOT_SUPPORTED
        }
    }
}

/// `OSStatus AudioConverterSetProperty(AudioConverterRef,
/// AudioConverterPropertyID, UInt32, const void *)`
///
/// The quality dials are accepted and dropped, because SDL's resampler has one
/// quality and a caller that asked for a better one is not owed an error - it
/// gets conversion either way. Everything else is refused rather than silently
/// ignored: a channel map or a priming setting that did nothing would change
/// what comes out.
pub unsafe extern "C" fn AudioConverterSetProperty(
    handle: *mut c_void,
    id: u32,
    _size: u32,
    _data: *const c_void,
) -> i32 {
    if converter_for(handle).is_none() {
        return PARAM_ERROR;
    }
    if id == property::DECOMPRESSION_MAGIC_COOKIE {
        let cookie = match (_size > 0, _data.is_null()) {
            // SAFETY: the caller says the cookie is readable for its own size.
            (true, false) => unsafe {
                std::slice::from_raw_parts(_data.cast::<u8>(), _size as usize)
            },
            _ => return PARAM_ERROR,
        };
        let Some(converter) = converter_for(handle) else {
            return PARAM_ERROR;
        };
        let mut converter = converter.lock().unwrap_or_else(|e| e.into_inner());
        return match converter.decode.as_mut() {
            Some(decode) => decode.adopt(cookie),
            None => PROPERTY_NOT_SUPPORTED,
        };
    }
    if id == property::ENCODE_BIT_RATE {
        let wanted = match (_size as usize >= 4, _data.is_null()) {
            // SAFETY: the caller says four bytes are readable.
            (true, false) => i64::from(unsafe { *_data.cast::<u32>() }),
            _ => return PARAM_ERROR,
        };
        let Some(converter) = converter_for(handle) else {
            return PARAM_ERROR;
        };
        let mut converter = converter.lock().unwrap_or_else(|e| e.into_inner());
        return match converter.aac.as_mut() {
            Some(aac) => aac.reopen(wanted),
            None => PROPERTY_NOT_SUPPORTED,
        };
    }
    match id {
        property::SAMPLE_RATE_CONVERTER_QUALITY
        | property::CALCULATE_INPUT_BUFFER_SIZE
        | property::CALCULATE_OUTPUT_BUFFER_SIZE
        | property::PRIME_METHOD
        | property::PRIME_INFO => SUCCESS,
        _ => {
            crate::trace::say(
                format_args!("AudioConverterSetProperty {}", crate::trace::code(id)),
                PROPERTY_NOT_SUPPORTED,
            );
            PROPERTY_NOT_SUPPORTED
        }
    }
}

/// `AudioConverterComplexInputDataProc`: the callback that supplies input.
type InputProc = unsafe extern "C" fn(
    *mut c_void,
    *mut u32,
    *mut AudioBufferList,
    *mut *mut c_void,
    *mut c_void,
) -> i32;

/// `OSStatus AudioConverterFillComplexBuffer(AudioConverterRef,
/// AudioConverterComplexInputDataProc, void *, UInt32 *, AudioBufferList *,
/// AudioStreamPacketDescription *)`
///
/// The pull loop, and the shape of it is the interface: the caller says how
/// many output packets it wants, this asks the callback for input until SDL has
/// produced that much, and reports back how many packets were actually
/// produced. A callback that supplies nothing ends the loop - that is how a
/// caller signals end of stream - and the count written back is what it reads
/// to know the stream is over.
///
/// # Safety
///
/// `packets` must be a writable `UInt32`, `output` a writable `AudioBufferList`
/// whose buffers are writable for their own `mDataByteSize`, and `input` a
/// host-callable input procedure.
pub unsafe extern "C" fn AudioConverterFillComplexBuffer(
    handle: *mut c_void,
    input: Option<InputProc>,
    input_data: *mut c_void,
    packets: *mut u32,
    output: *mut AudioBufferList,
    descriptions: *mut PacketDescription,
) -> i32 {
    if packets.is_null() || output.is_null() {
        return PARAM_ERROR;
    }
    let Some(converter) = converter_for(handle) else {
        return PARAM_ERROR;
    };
    let Some(input) = input else {
        unsafe { *packets = 0 };
        return PARAM_ERROR;
    };
    let mut converter = converter.lock().unwrap_or_else(|e| e.into_inner());
    if converter.aac.is_some() {
        // SAFETY: the caller's own parameters, forwarded unchanged.
        return unsafe { fill_aac(&mut converter, input, input_data, packets, output, descriptions) };
    }

    let out = unsafe { &mut *output };
    let destination = converter.destination;
    let channels = destination.channels_per_frame.max(1) as usize;
    // How many buffers the output is spread over, and how much of a frame each
    // one holds: a non-interleaved format puts one channel in each, and an
    // interleaved one puts the whole frame in the first.
    let planes = match destination.non_interleaved() {
        true => channels.min(out.count as usize),
        false => 1,
    };
    let plane_frame = destination.bytes_per_frame.max(1) as usize;
    if out.count == 0 || out.count as usize > MAX_BUFFERS || planes == 0 {
        unsafe { *packets = 0 };
        return PARAM_ERROR;
    }
    if out.buffers[..planes].iter().any(|b| b.data.is_null()) {
        unsafe { *packets = 0 };
        return PARAM_ERROR;
    }

    // In frames, which for linear PCM is also in packets: every buffer has to
    // hold the whole of what is produced, so the smallest of them is the room.
    let mut room = unsafe { *packets } as usize;
    for buffer in &out.buffers[..planes] {
        room = room.min(buffer.byte_size as usize / plane_frame);
    }

    // What SDL hands back is interleaved whatever the destination's layout is,
    // so it is taken into this scratch and dealt out to the buffers below.
    let stream_frame = match destination.non_interleaved() {
        true => plane_frame * channels,
        false => plane_frame,
    };
    converter.scratch.clear();
    converter.scratch.resize(room * stream_frame, 0);

    let mut produced = 0usize;
    while produced < converter.scratch.len() {
        // SAFETY: a stream this crate made.
        if unsafe { sdl3::audio::available(converter.stream) } == 0 {
            let more = match converter.decode.is_some() {
                // SAFETY: the caller's input procedure.
                true => unsafe { feed_packets(&mut converter, input, input_data) },
                false => feed(&mut converter, input, input_data),
            };
            if !more {
                break;
            }
        }
        let taken =
            unsafe { sdl3::audio::get(converter.stream, &mut converter.scratch[produced..]) };
        if taken == 0 {
            break;
        }
        produced += taken;
    }
    // A partial frame is no frame: half of one written into a caller's buffer
    // is a click, and the count reported back would not account for it.
    let frames = produced / stream_frame;

    for (plane, buffer) in out.buffers[..planes].iter_mut().enumerate() {
        // SAFETY: the caller says the buffer is writable for `mDataByteSize`,
        // and `room` was measured against that.
        let into = unsafe {
            std::slice::from_raw_parts_mut(buffer.data.cast::<u8>(), frames * plane_frame)
        };
        match destination.non_interleaved() {
            true => unweave(&converter.scratch, into, plane, plane_frame, stream_frame),
            false => into.copy_from_slice(&converter.scratch[..frames * plane_frame]),
        }
        buffer.byte_size = (frames * plane_frame) as u32;
    }

    unsafe { *packets = frames as u32 };
    SUCCESS
}

/// Hand back as many encoded packets as the caller has room for.
///
/// AAC takes a whole frame at a time, so input is pulled and held until there
/// is one, and a caller asking for a packet before that gets none rather than
/// a short one.
///
/// # Safety
///
/// As [`AudioConverterFillComplexBuffer`], and `descriptions` null or writable
/// for `*packets` of them.
unsafe fn fill_aac(
    converter: &mut Converter,
    input: InputProc,
    input_data: *mut c_void,
    packets: *mut u32,
    output: *mut AudioBufferList,
    descriptions: *mut PacketDescription,
) -> i32 {
    // SAFETY: the caller says both are writable, and the list has a buffer.
    let (wanted, out) = unsafe { (*packets as usize, &mut *output) };
    if out.count == 0 || out.buffers[0].data.is_null() {
        unsafe { *packets = 0 };
        return PARAM_ERROR;
    }
    // SAFETY: the caller says the first buffer is writable for its own size.
    let into = unsafe {
        std::slice::from_raw_parts_mut(
            out.buffers[0].data.cast::<u8>(),
            out.buffers[0].byte_size as usize,
        )
    };

    let mut written = 0usize;
    let mut used = 0usize;
    while written < wanted {
        let Some(aac) = converter.aac.as_mut() else {
            break;
        };
        if let Some(packet) = aac.done.front() {
            if used + packet.len() > into.len() {
                break;
            }
            let packet = aac.done.pop_front().unwrap_or_default();
            into[used..used + packet.len()].copy_from_slice(&packet);
            if !descriptions.is_null() {
                // SAFETY: the caller says there is room for `wanted` of them.
                unsafe {
                    *descriptions.add(written) = PacketDescription {
                        start_offset: used as i64,
                        variable_frames_in_packet: 0,
                        data_byte_size: packet.len() as u32,
                    }
                };
            }
            used += packet.len();
            written += 1;
            continue;
        }
        if aac.drained {
            break;
        }
        if !pump(converter, input, input_data) {
            break;
        }
    }
    out.buffers[0].byte_size = used as u32;
    // SAFETY: the caller's out parameter.
    unsafe { *packets = written as u32 };
    SUCCESS
}

/// Take one helping of input through the encoder, or drain it at end of
/// stream. `false` once there is nothing more to come.
fn pump(converter: &mut Converter, input: InputProc, input_data: *mut c_void) -> bool {
    let Some((frame, channels)) = converter.aac.as_ref().map(|a| (a.frame, a.channels)) else {
        return false;
    };
    let samples = frame * channels;
    let more = feed(converter, input, input_data);
    converter.scratch.clear();
    converter.scratch.resize(samples * size_of::<f32>(), 0);
    // SAFETY: a stream this crate made, and a live slice.
    let taken = unsafe { sdl3::audio::get(converter.stream, &mut converter.scratch) };
    let fresh: Vec<f32> = converter.scratch[..taken - taken % size_of::<f32>()]
        .chunks_exact(size_of::<f32>())
        .map(|b| f32::from_le_bytes(b.try_into().unwrap_or_default()))
        .collect();
    let Some(aac) = converter.aac.as_mut() else {
        return false;
    };
    aac.waiting.extend(fresh.iter().copied());
    while aac.waiting.len() >= samples {
        let interleaved: Vec<f32> = aac.waiting.drain(..samples).collect();
        aac.send_frame(&interleaved);
    }
    if !more && fresh.is_empty() {
        // A short last frame is padded, because dropping it loses the tail.
        aac.finish();
        return false;
    }
    true
}

impl Aac {
    /// Open the encoder again at a bitrate the caller asked for, which is only
    /// settable before anything has been encoded.
    fn reopen(&mut self, bitrate: i64) -> i32 {
        if bitrate <= 0 {
            return PARAM_ERROR;
        }
        if bitrate == self.bitrate {
            return SUCCESS;
        }
        let Some(encoder) = avcodec::open_aac(self.rate as i32, self.channels as i32, bitrate)
        else {
            return UNSPECIFIED;
        };
        let Some(cookie) = encoder
            .extradata()
            .and_then(|config| avcodec::magic_cookie(config, bitrate))
        else {
            return UNSPECIFIED;
        };
        self.frame = match encoder.frame_size() {
            0 => AAC_FRAME,
            frame => frame,
        };
        self.encoder = encoder;
        self.cookie = cookie;
        self.bitrate = bitrate;
        self.sent = 0;
        self.done.clear();
        self.waiting.clear();
        SUCCESS
    }

    /// Deinterleave one frame into the planes the encoder reads, hand it over
    /// and take whatever came out.
    fn send_frame(&mut self, interleaved: &[f32]) {
        let frames = interleaved.len() / self.channels.max(1);
        let mut planar = vec![0f32; interleaved.len()];
        for (frame, samples) in interleaved.chunks_exact(self.channels).enumerate() {
            for (channel, sample) in samples.iter().enumerate() {
                planar[channel * frames + frame] = *sample;
            }
        }
        if self.encoder.send_audio(&planar, self.channels, self.sent) {
            self.sent += frames as i64;
        }
        self.collect();
    }

    fn collect(&mut self) {
        while let Some(packet) = self.encoder.receive() {
            self.done.push_back(packet.data.to_vec());
        }
    }

    /// Pad the tail to a whole frame, flush, and take the last packets.
    fn finish(&mut self) {
        if self.drained {
            return;
        }
        self.drained = true;
        if !self.waiting.is_empty() {
            let mut last = std::mem::take(&mut self.waiting);
            last.resize(self.frame * self.channels, 0.0);
            self.send_frame(&last);
        }
        self.encoder.flush();
        self.collect();
    }
}

/// Pull compressed packets from the caller and decode them into the resampler.
///
/// A compressed supply is described packet by packet, because the packets vary
/// in size: without those descriptions there is no way to tell where one ends.
///
/// # Safety
///
/// `input` must be a host-callable input procedure.
unsafe fn feed_packets(
    converter: &mut Converter,
    input: InputProc,
    input_data: *mut c_void,
) -> bool {
    let mut wanted = 32u32;
    let mut list = AudioBufferList {
        count: 1,
        buffers: [crate::render::AudioBuffer {
            channels: converter.source.channels_per_frame,
            byte_size: 0,
            data: std::ptr::null_mut(),
        }; MAX_BUFFERS],
    };
    let mut descriptions: *mut c_void = std::ptr::null_mut();
    // SAFETY: the caller's procedure, with structures that outlive the call.
    let status = unsafe {
        input(
            input_data,
            &mut wanted,
            &mut list,
            &mut descriptions,
            input_data,
        )
    };
    if status != SUCCESS || wanted == 0 || list.count == 0 || list.buffers[0].data.is_null() {
        // SAFETY: a stream this crate made.
        unsafe { sdl3::audio::flush(converter.stream) };
        return false;
    }
    let supplied = list.buffers[0].byte_size as usize;
    // SAFETY: the procedure says the buffer holds this many readable bytes.
    let bytes = unsafe { std::slice::from_raw_parts(list.buffers[0].data.cast::<u8>(), supplied) };
    let descriptions = descriptions.cast::<PacketDescription>();

    let mut decoded = Vec::new();
    for packet in 0..wanted as usize {
        let (at, size) = match descriptions.is_null() {
            // Undescribed, so the whole supply is the one packet it must be.
            true if packet == 0 => (0usize, supplied),
            true => break,
            // SAFETY: the procedure says it described `wanted` packets.
            false => unsafe {
                let description = *descriptions.add(packet);
                (
                    description.start_offset.max(0) as usize,
                    description.data_byte_size as usize,
                )
            },
        };
        let Some(compressed) = bytes.get(at..at + size) else {
            break;
        };
        let Some(decode) = converter.decode.as_mut() else {
            return false;
        };
        if !decode.decoder.send(compressed, 0) {
            continue;
        }
        while let Some((samples, _)) = decode.decoder.receive() {
            decoded.extend(samples.iter().flat_map(|s| s.to_le_bytes()));
        }
    }
    if decoded.is_empty() {
        return true;
    }
    converter.held = decoded;
    // SAFETY: a stream this crate made, and a live slice.
    unsafe { sdl3::audio::put(converter.stream, &converter.held) }
}

/// Lay one channel's own buffer into its place in an interleaved stream.
///
/// `plane_frame` is what one frame takes in the channel's buffer and
/// `stream_frame` what it takes in the stream, so the channel's slot is the
/// `plane`th of them. The two are what a non-interleaved description means:
/// `mBytesPerFrame` counts one channel, and the stream SDL takes counts all of
/// them.
fn weave(from: &[u8], into: &mut [u8], plane: usize, plane_frame: usize, stream_frame: usize) {
    let at = plane * plane_frame;
    for (frame, sample) in from.chunks_exact(plane_frame).enumerate() {
        let to = frame * stream_frame + at;
        if to + plane_frame > into.len() {
            return;
        }
        into[to..to + plane_frame].copy_from_slice(sample);
    }
}

/// Take one channel back out of an interleaved stream: [`weave`] the other way,
/// for the buffers a caller hands a converter to fill.
fn unweave(from: &[u8], into: &mut [u8], plane: usize, plane_frame: usize, stream_frame: usize) {
    let at = plane * plane_frame;
    for (frame, sample) in into.chunks_exact_mut(plane_frame).enumerate() {
        let take = frame * stream_frame + at;
        if take + plane_frame > from.len() {
            return;
        }
        sample.copy_from_slice(&from[take..take + plane_frame]);
    }
}

/// Ask the caller's input procedure for more, and give it to SDL.
///
/// `false` when it supplies nothing, which is end of stream: SDL is flushed so
/// the resampler hands back its tail rather than holding samples for input that
/// is never coming.
fn feed(converter: &mut Converter, input: InputProc, input_data: *mut c_void) -> bool {
    let mut wanted = 4096u32;
    let mut list = AudioBufferList {
        count: 1,
        buffers: [crate::render::AudioBuffer {
            channels: converter.source.channels_per_frame,
            byte_size: 0,
            data: std::ptr::null_mut(),
        }; MAX_BUFFERS],
    };
    // SAFETY: `input` is a host-callable pointer this runtime was handed for
    // the guest's procedure, and both structures outlive the call. The packet
    // description list is null, which is what a caller of a PCM converter
    // passes.
    let status = unsafe {
        input(
            input_data,
            &mut wanted,
            &mut list,
            std::ptr::null_mut(),
            input_data,
        )
    };
    if status != SUCCESS || list.count == 0 {
        // SAFETY: a stream this crate made.
        unsafe { sdl3::audio::flush(converter.stream) };
        return false;
    }
    let channels = converter.source.channels_per_frame.max(1) as usize;
    let planes = match converter.source.non_interleaved() {
        true => channels.min(list.count as usize),
        false => 1,
    };
    let plane_frame = converter.source.bytes_per_frame.max(1) as usize;
    // Frames the procedure supplied, which is the smallest of what it put in
    // each plane and of what it says it supplied in packets.
    let mut frames = wanted as usize * converter.source.frames_per_packet.max(1) as usize;
    for buffer in &list.buffers[..planes] {
        if buffer.data.is_null() {
            frames = 0;
            break;
        }
        frames = frames.min(buffer.byte_size as usize / plane_frame);
    }
    if frames == 0 {
        unsafe { sdl3::audio::flush(converter.stream) };
        return false;
    }

    // SDL takes one interleaved stream, so a planar supply is woven together
    // here rather than put a channel at a time - which would play as the left
    // channel followed by the right.
    let stream_frame = match converter.source.non_interleaved() {
        true => plane_frame * channels,
        false => plane_frame,
    };
    converter.held.clear();
    converter.held.resize(frames * stream_frame, 0);
    for (plane, buffer) in list.buffers[..planes].iter().enumerate() {
        // SAFETY: the guest's procedure says this buffer holds `mDataByteSize`
        // readable bytes, and `frames` was measured against that.
        let from =
            unsafe { std::slice::from_raw_parts(buffer.data.cast::<u8>(), frames * plane_frame) };
        match converter.source.non_interleaved() {
            true => weave(from, &mut converter.held, plane, plane_frame, stream_frame),
            false => converter.held.copy_from_slice(from),
        }
    }
    // SAFETY: a stream this crate made, and a live slice.
    unsafe { sdl3::audio::put(converter.stream, &converter.held) }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn format(rate: f64, channels: u32) -> Format {
        Format {
            sample_rate: rate,
            channels_per_frame: channels,
            bytes_per_frame: 4 * channels,
            bytes_per_packet: 4 * channels,
            ..Format::default()
        }
    }

    /// A format SDL cannot name is refused at creation rather than accepted and
    /// then silently producing nothing.
    #[test]
    fn a_compressed_format_is_refused() {
        let mut handle = std::ptr::null_mut();
        let aac = Format {
            format_id: fourcc(b"aac "),
            ..format(44100.0, 2)
        };
        let pcm = format(48000.0, 2);
        // SAFETY: two live descriptions and a writable slot.
        assert_eq!(
            unsafe { AudioConverterNew(&aac, &pcm, &mut handle) },
            FORMAT_NOT_SUPPORTED
        );
        assert!(handle.is_null());
    }

    /// Two planar channels become one interleaved stream and come back out of
    /// it, which is the whole of what a non-interleaved format asks for.
    #[test]
    fn a_planar_channel_weaves_into_its_own_slot_and_back() {
        let (left, right) = (*b"L0L1L2L3", *b"R0R1R2R3");
        let mut stream = [0u8; 16];
        weave(&left, &mut stream, 0, 2, 4);
        weave(&right, &mut stream, 1, 2, 4);
        assert_eq!(&stream, b"L0R0L1R1L2R2L3R3");

        let (mut back_left, mut back_right) = ([0u8; 8], [0u8; 8]);
        unweave(&stream, &mut back_left, 0, 2, 4);
        unweave(&stream, &mut back_right, 1, 2, 4);
        assert_eq!(&back_left, &left);
        assert_eq!(&back_right, &right);
    }

    /// A stream shorter than the buffer it is dealt into stops rather than
    /// reading past it: what SDL had is what the caller is told it produced.
    #[test]
    fn weaving_stops_at_the_end_of_what_there_is() {
        let mut half = [b'.'; 8];
        unweave(b"L0R0L1R1", &mut half, 0, 2, 4);
        assert_eq!(&half, b"L0L1....");
    }

    /// A handle this crate did not make is a parameter error rather than a
    /// dereference of whatever it is.
    #[test]
    fn a_foreign_handle_is_refused() {
        let mut bogus = 0u8;
        let handle = (&mut bogus as *mut u8).cast::<c_void>();
        // SAFETY: a pointer that is not a converter, which is the case being
        // tested.
        unsafe {
            assert_eq!(AudioConverterDispose(handle), PARAM_ERROR);
            assert_eq!(AudioConverterReset(handle), PARAM_ERROR);
        }
    }
}
