//! The compression session, which encodes what the guest hands it.

use std::ffi::c_void;
use std::sync::Mutex;

use corefoundation::base::CFTypeRef;
use objc::class::Class;

use crate::annexb;
use crate::types::OSStatus;

const SUCCESS: i32 = 0;
const INVALID_SESSION: i32 = crate::constants::kVTInvalidSessionErr;
const NO_ENCODER: i32 = crate::constants::kVTCouldNotFindVideoEncoderErr;
const ASSURE_NOW: u32 = 1;

pub(crate) type OutputCallback =
    unsafe extern "C" fn(*mut c_void, *mut c_void, OSStatus, u32, CFTypeRef);

pub(crate) struct Session {
    encoder: Mutex<Option<avcodec::Encoder>>,
    /// Frames in, packets out and samples handed over, for the one line a
    /// finished session reports.
    tally: [std::sync::atomic::AtomicUsize; 3],
    callback: Option<OutputCallback>,
    refcon: usize,
    width: i32,
    height: i32,
    source_attributes: usize,
    pool: Mutex<usize>,
    properties: Mutex<Vec<(String, usize)>>,
    format: Mutex<usize>,
}

fn class() -> &'static Class {
    static CLASS: std::sync::OnceLock<usize> = std::sync::OnceLock::new();
    let addr = *CLASS.get_or_init(|| {
        corefoundation::bootstrap();
        let class =
            corefoundation::boxed::register::<Session>(c"__NSVTCompressionSession", None, true);
        objc::class::ptr(class) as usize
    });
    // SAFETY: the registered class lives for the process.
    unsafe { &*(addr as *const Class) }
}

pub(crate) fn session<'a>(handle: CFTypeRef) -> Option<&'a Session> {
    if handle.is_null() {
        return None;
    }
    // SAFETY: a live CF object whose class is checked first.
    unsafe { corefoundation::boxed::contents::<Session>(handle, class()) }.map(|s| &*s)
}

pub(crate) fn create(
    width: i32,
    height: i32,
    source_attributes: CFTypeRef,
    callback: Option<OutputCallback>,
    refcon: *mut c_void,
) -> Option<CFTypeRef> {
    if width <= 0 || height <= 0 {
        eprintln!("rosemary: videotoolbox: refusing {width}x{height}");
        return None;
    }
    if !avcodec::available() {
        return None;
    }
    if !source_attributes.is_null() {
        // SAFETY: a CF object the caller passed; kept for the session.
        unsafe { corefoundation::api::CFRetain(source_attributes) };
    }
    let object = corefoundation::boxed::make(
        class(),
        Session {
            encoder: Mutex::new(None),
            tally: Default::default(),
            callback,
            refcon: refcon as usize,
            width,
            height,
            source_attributes: source_attributes as usize,
            pool: Mutex::new(0),
            properties: Mutex::new(Vec::new()),
            format: Mutex::new(0),
        },
    );
    (!object.is_null()).then_some(object)
}

impl Session {
    pub(crate) fn set_property(&self, key: CFTypeRef, value: CFTypeRef) -> OSStatus {
        let name = crate::compression::describe(key);
        if !value.is_null() {
            // SAFETY: a CF object the caller passed; kept until replaced.
            unsafe { corefoundation::api::CFRetain(value) };
        }
        let mut held = self.properties.lock().unwrap_or_else(|e| e.into_inner());
        if let Some(slot) = held.iter_mut().find(|(stored, _)| *stored == name) {
            // SAFETY: retained when it was stored here.
            unsafe { corefoundation::api::CFRelease(slot.1 as CFTypeRef) };
            slot.1 = value as usize;
            return SUCCESS;
        }
        held.push((name, value as usize));
        SUCCESS
    }

    pub(crate) fn copy_property(&self, key: CFTypeRef, out: *mut CFTypeRef) -> OSStatus {
        if out.is_null() {
            return INVALID_SESSION;
        }
        // SAFETY: the caller's out parameter.
        unsafe { *out = std::ptr::null() };
        let name = crate::compression::describe(key);
        let held = self.properties.lock().unwrap_or_else(|e| e.into_inner());
        let Some((_, value)) = held.iter().find(|(stored, _)| *stored == name) else {
            return crate::constants::kVTPropertyNotSupportedErr;
        };
        let value = *value as CFTypeRef;
        if !value.is_null() {
            // SAFETY: a live CF object this session holds.
            unsafe { corefoundation::api::CFRetain(value) };
        }
        // SAFETY: the caller's out parameter.
        unsafe { *out = value };
        SUCCESS
    }

    /// A numeric property the guest set, if it set one.
    fn number(&self, name: &str) -> Option<i64> {
        let held = self.properties.lock().unwrap_or_else(|e| e.into_inner());
        let (_, value) = held.iter().find(|(stored, _)| stored == name)?;
        // SAFETY: a CF object this session retained when it was stored.
        let (number, _) = unsafe {
            corefoundation::collections::number_value(*value as CFTypeRef)
        }?;
        match number {
            corefoundation::collections::Number::Integer(value) => Some(value),
            corefoundation::collections::Number::Float(value) => Some(value as i64),
        }
    }

    pub(crate) fn pool(&self) -> CFTypeRef {
        let mut held = self.pool.lock().unwrap_or_else(|e| e.into_inner());
        if *held != 0 {
            return *held as CFTypeRef;
        }
        let pool = crate::compression::pool_for(
            self.source_attributes as CFTypeRef,
            self.width,
            self.height,
        );
        *held = pool as usize;
        pool
    }

    fn count(&self, which: usize) {
        self.tally[which].fetch_add(1, std::sync::atomic::Ordering::Relaxed);
    }

    /// What this session did, which is the only way to tell a recorder that
    /// never sent a frame from an encoder that never produced one.
    fn report(&self, what: &str) {
        if !crate::compression::spiking() {
            return;
        }
        let read = |which: usize| self.tally[which].load(std::sync::atomic::Ordering::Relaxed);
        eprintln!(
            "rosemary: videotoolbox: {what} frames {} packets {} samples {}",
            read(0),
            read(1),
            read(2)
        );
    }

    pub(crate) fn encode(
        &self,
        buffer: CFTypeRef,
        pts: coremedia::CMTime,
        duration: coremedia::CMTime,
        frame_refcon: *mut c_void,
    ) -> OSStatus {
        self.count(0);
        let mut guard = self.encoder.lock().unwrap_or_else(|e| e.into_inner());
        if guard.is_none() {
            *guard = avcodec::open_h264(
                self.width as u32,
                self.height as u32,
                self.number("AverageBitRate").unwrap_or(6_000_000),
                self.number("MaxKeyFrameInterval").unwrap_or(180) as i32,
            );
        }
        let Some(encoder) = guard.as_mut() else {
            eprintln!(
                "rosemary: videotoolbox: no h264 encoder for {}x{}",
                self.width, self.height
            );
            return NO_ENCODER;
        };
        // SAFETY: the caller states this is a pixel buffer.
        if unsafe { corevideo::pixel_buffer::CVPixelBufferLockBaseAddress(buffer, 1) } != 0 {
            eprintln!("rosemary: videotoolbox: the frame would not lock");
            return INVALID_SESSION;
        }
        // SAFETY: locked just above, so the pixels are addressable.
        let base = unsafe { corevideo::pixel_buffer::CVPixelBufferGetBaseAddress(buffer) };
        // SAFETY: as above.
        let stride = unsafe { corevideo::pixel_buffer::CVPixelBufferGetBytesPerRow(buffer) };
        let sent = if base.is_null() || stride == 0 {
            false
        } else {
            // SAFETY: the buffer covers its own stride for every row.
            let pixels =
                unsafe { std::slice::from_raw_parts(base.cast::<u8>(), stride * self.height as usize) };
            encoder.send_video(pixels, stride, milliseconds(pts))
        };
        // SAFETY: balanced with the lock above.
        unsafe { corevideo::pixel_buffer::CVPixelBufferUnlockBaseAddress(buffer, 1) };
        if !sent {
            eprintln!("rosemary: videotoolbox: the frame was refused (stride {stride})");
            return INVALID_SESSION;
        }
        self.drain(encoder, duration, frame_refcon);
        SUCCESS
    }

    /// Drop the encoder, so a stopped recording frees it at once.
    pub(crate) fn invalidate(&self) {
        self.report("stopped");
        let mut guard = self.encoder.lock().unwrap_or_else(|e| e.into_inner());
        *guard = None;
    }

    pub(crate) fn complete(&self) -> OSStatus {
        let mut guard = self.encoder.lock().unwrap_or_else(|e| e.into_inner());
        let Some(encoder) = guard.as_mut() else {
            return INVALID_SESSION;
        };
        encoder.flush();
        self.drain(encoder, coremedia::CMTime::INVALID, std::ptr::null_mut());
        drop(guard);
        self.report("completed");
        SUCCESS
    }

    /// Hand every packet the encoder has ready to the guest's callback.
    fn drain(
        &self,
        encoder: &mut avcodec::Encoder,
        duration: coremedia::CMTime,
        frame_refcon: *mut c_void,
    ) {
        let Some(callback) = self.callback else {
            eprintln!("rosemary: videotoolbox: the session has no callback");
            return;
        };
        loop {
            let Some(packet) = encoder.receive() else {
                return;
            };
            self.count(1);
            let avcc = annexb::to_avcc(packet.data);
            let pts = packet.pts;
            let inline =
                annexb::parameter_sets(packet.data).map(|(sps, pps)| (sps.to_vec(), pps.to_vec()));
            let format = self.format_description(encoder, inline);
            if format.is_null() || avcc.is_empty() {
                continue;
            }
            let Some(sample) = sample_buffer(&avcc, format, pts, duration) else {
                continue;
            };
            self.count(2);
            // SAFETY: the guest's callback, with the sample it expects.
            unsafe {
                callback(self.refcon as *mut c_void, frame_refcon, SUCCESS, 0, sample);
                corefoundation::api::CFRelease(sample);
            }
        }
    }

    /// The stream's parameter sets, made once from the encoder's own header.
    ///
    /// An encoder asked for a global header reports them there and leaves them
    /// out of its packets; one that was not writes them inline instead, so the
    /// packet is read when the header has none.
    fn format_description(
        &self,
        encoder: &avcodec::Encoder,
        inline: Option<(Vec<u8>, Vec<u8>)>,
    ) -> CFTypeRef {
        let mut held = self.format.lock().unwrap_or_else(|e| e.into_inner());
        if *held != 0 {
            return *held as CFTypeRef;
        }
        let sets = encoder
            .extradata()
            .and_then(annexb::parameter_sets)
            .map(|(sps, pps)| (sps.to_vec(), pps.to_vec()))
            .or(inline);
        let Some((sps, pps)) = sets else {
            eprintln!("rosemary: videotoolbox: the encoder reported no parameter sets");
            return std::ptr::null();
        };
        let pointers = [sps.as_ptr(), pps.as_ptr()];
        let sizes = [sps.len(), pps.len()];
        let mut format: CFTypeRef = std::ptr::null();
        // SAFETY: two parameter sets with matching lengths, and a local out.
        let status = unsafe {
            coremedia::format_description::CMVideoFormatDescriptionCreateFromH264ParameterSets(
                std::ptr::null(),
                2,
                pointers.as_ptr(),
                sizes.as_ptr(),
                4,
                &mut format,
            )
        };
        if status != 0 {
            eprintln!("rosemary: videotoolbox: the parameter sets were refused ({status})");
            return std::ptr::null();
        }
        *held = format as usize;
        format
    }
}

fn milliseconds(time: coremedia::CMTime) -> i64 {
    match time.timescale {
        0 => 0,
        scale => time.value.saturating_mul(1000) / i64::from(scale),
    }
}

/// A sample buffer holding `avcc`, which the guest writes into its container.
fn sample_buffer(
    avcc: &[u8],
    format: CFTypeRef,
    pts: i64,
    duration: coremedia::CMTime,
) -> Option<CFTypeRef> {
    let mut block: *const c_void = std::ptr::null();
    // SAFETY: this runtime allocates the memory; a local out parameter.
    let status = unsafe {
        coremedia::block_buffer::CMBlockBufferCreateWithMemoryBlock(
            std::ptr::null(),
            std::ptr::null_mut(),
            avcc.len(),
            std::ptr::null(),
            std::ptr::null(),
            0,
            avcc.len(),
            ASSURE_NOW,
            &mut block,
        )
    };
    if status != 0 || block.is_null() {
        return None;
    }
    let mut data: *mut u8 = std::ptr::null_mut();
    let (mut at_offset, mut total) = (0usize, 0usize);
    // SAFETY: a block buffer this call just made, with memory assured.
    let status = unsafe {
        coremedia::block_buffer::CMBlockBufferGetDataPointer(
            block,
            0,
            &mut at_offset,
            &mut total,
            &mut data,
        )
    };
    if status != 0 || data.is_null() || total < avcc.len() {
        // SAFETY: made above and owned here.
        unsafe { corefoundation::api::CFRelease(block.cast()) };
        return None;
    }
    // SAFETY: the block is at least as long as the bytes being written.
    unsafe { std::ptr::copy_nonoverlapping(avcc.as_ptr(), data, avcc.len()) };
    let timing = coremedia::sample_buffer::CMSampleTimingInfo {
        duration,
        // SAFETY: a plain constructor over two scalars.
        presentation_time_stamp: coremedia::CMTimeMake(pts, 1000),
        decode_time_stamp: coremedia::CMTime::INVALID,
    };
    let sizes = [avcc.len()];
    let mut sample: *const c_void = std::ptr::null();
    // SAFETY: one sample, with its timing and size, and a local out parameter.
    let status = unsafe {
        coremedia::sample_buffer::CMSampleBufferCreate(
            std::ptr::null(),
            block,
            1,
            None,
            std::ptr::null_mut(),
            format.cast(),
            1,
            1,
            &timing,
            1,
            sizes.as_ptr(),
            &mut sample,
        )
    };
    // SAFETY: the sample retains it, so this call's own reference goes.
    unsafe { corefoundation::api::CFRelease(block.cast()) };
    (status == 0 && !sample.is_null()).then(|| sample.cast())
}

#[cfg(test)]
mod tests {
    use corefoundation::base::CFTypeRef;

    fn empty() -> super::Session {
        super::Session {
            encoder: std::sync::Mutex::new(None),
            callback: None,
            refcon: 0,
            width: 16,
            height: 16,
            source_attributes: 0,
            pool: std::sync::Mutex::new(0),
            properties: std::sync::Mutex::new(Vec::new()),
            format: std::sync::Mutex::new(0),
        }
    }

    /// `property` refused every set, so a bitrate the guest asked for was lost.
    #[test]
    fn a_property_the_guest_sets_comes_back() {
        corefoundation::bootstrap();
        let session = empty();
        let key = corefoundation::string::from_bytes(b"AverageBitRate", false);
        let wanted: i64 = 6_000_000;
        let value = corefoundation::collections::new_number(
            corefoundation::collections::Number::Integer(wanted),
        );
        assert_eq!(session.set_property(key.cast(), value.cast()), super::SUCCESS);
        let mut out: CFTypeRef = std::ptr::null();
        assert_eq!(session.copy_property(key.cast(), &mut out), super::SUCCESS);
        assert!(!out.is_null(), "the stored value came back null");
        assert_eq!(session.number("AverageBitRate"), Some(wanted));
    }

    #[test]
    fn a_property_never_set_is_not_supported() {
        corefoundation::bootstrap();
        let session = empty();
        let key = corefoundation::string::from_bytes(b"AverageBitRate", false);
        let mut out: CFTypeRef = std::ptr::null();
        assert_eq!(
            session.copy_property(key.cast(), &mut out),
            crate::constants::kVTPropertyNotSupportedErr
        );
        assert!(out.is_null());
    }
}
