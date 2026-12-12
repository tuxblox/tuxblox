#![allow(non_snake_case)]

use crate::constants::{
    kVTCouldNotFindVideoDecoderErr, kVTCouldNotFindVideoEncoderErr, kVTInvalidSessionErr,
    kVTVideoDecoderMalfunctionErr,
};
use crate::types::{
    OSStatus, VTCompressionSessionRef, VTDecodeFrameFlags, VTDecodeInfoFlags,
    VTDecompressionSessionRef, VTEncodeInfoFlags,
};
use corefoundation::{api::CFAllocatorRef, base::CFTypeRef, collections::CFDictionaryRef};
use coremedia::format_description::CMVideoFormatDescriptionRef;
use coremedia::sample_buffer::CMSampleBufferRef;
use coremedia::CMTime;

pub(crate) const KEYS: &[(&str, &str)] = &[
    (
        "_kVTCompressionPropertyKey_AllowFrameReordering",
        "AllowFrameReordering",
    ),
    (
        "_kVTCompressionPropertyKey_AverageBitRate",
        "AverageBitRate",
    ),
    (
        "_kVTCompressionPropertyKey_MaxKeyFrameInterval",
        "MaxKeyFrameInterval",
    ),
    ("_kVTCompressionPropertyKey_RealTime", "RealTime"),
    (
        "_kVTCompressionPropertyKey_UsingHardwareAcceleratedVideoEncoder",
        "UsingHardwareAcceleratedVideoEncoder",
    ),
    ("_kVTDecompressionPropertyKey_RealTime", "RealTime"),
    (
        "_kVTDecompressionPropertyKey_UsingHardwareAcceleratedVideoDecoder",
        "UsingHardwareAcceleratedVideoDecoder",
    ),
    (
        "_kVTVideoDecoderSpecification_EnableHardwareAcceleratedVideoDecoder",
        "EnableHardwareAcceleratedVideoDecoder",
    ),
    (
        "_kVTVideoDecoderSpecification_RequireHardwareAcceleratedVideoDecoder",
        "RequireHardwareAcceleratedVideoDecoder",
    ),
    ("_kVTVideoEncoderList_CodecType", "CodecType"),
    ("_kVTVideoEncoderList_EncoderName", "EncoderName"),
    (
        "_kVTVideoEncoderList_IsHardwareAccelerated",
        "IsHardwareAccelerated",
    ),
    (
        "_kVTVideoEncoderSpecification_EnableHardwareAcceleratedVideoEncoder",
        "EnableHardwareAcceleratedVideoEncoder",
    ),
    (
        "_kVTVideoEncoderSpecification_RequireHardwareAcceleratedVideoEncoder",
        "RequireHardwareAcceleratedVideoEncoder",
    ),
];

#[repr(C)]
pub struct VTDecompressionOutputCallbackRecord {
    pub decompression_output_callback: Option<unsafe extern "C" fn()>,
    pub decompression_output_ref_con: *mut std::ffi::c_void,
}

pub unsafe extern "C" fn VTDecompressionSessionCreate(
    _allocator: CFAllocatorRef,
    _videoFormatDescription: CMVideoFormatDescriptionRef,
    _videoDecoderSpecification: CFDictionaryRef,
    _destinationImageBufferAttributes: CFDictionaryRef,
    _outputCallback: *const VTDecompressionOutputCallbackRecord,
    _decompressionSessionOut: *mut VTDecompressionSessionRef,
) -> OSStatus {
    kVTCouldNotFindVideoDecoderErr
}

pub unsafe extern "C" fn VTDecompressionSessionDecodeFrame(
    _session: VTDecompressionSessionRef,
    _sampleBuffer: CMSampleBufferRef,
    _decodeFlags: VTDecodeFrameFlags,
    _sourceFrameRefCon: *mut std::ffi::c_void,
    _infoFlagsOut: *mut VTDecodeInfoFlags,
) -> OSStatus {
    kVTVideoDecoderMalfunctionErr
}

pub unsafe extern "C" fn VTDecompressionSessionInvalidate(_session: VTDecompressionSessionRef) {}

pub unsafe extern "C" fn VTDecompressionSessionWaitForAsynchronousFrames(
    _session: VTDecompressionSessionRef,
) -> OSStatus {
    kVTVideoDecoderMalfunctionErr
}

pub unsafe extern "C" fn VTDecompressionSessionCanAcceptFormatDescription(
    _session: VTDecompressionSessionRef,
    _newFormatDescription: CMVideoFormatDescriptionRef,
) -> bool {
    false
}

/// `ROSEMARY_SPIKE_VIDEO=1`: pretend an encode session exists and report every
/// call, to find out what a program's recorder asks for after the session.
///
/// THROWAWAY DIAGNOSTIC. Nothing here encodes anything, so a recording made
/// under it is empty. It exists to print the call sequence and the formats
/// asked for, which is what deciding how to build the real thing needs.
pub(crate) fn spiking() -> bool {
    static ON: std::sync::OnceLock<bool> = std::sync::OnceLock::new();
    *ON.get_or_init(|| {
        std::env::var_os("ROSEMARY_SPIKE_VIDEO").is_some_and(|value| value != "0")
    })
}

/// A four-character code the way CoreMedia writes one.
pub(crate) fn fourcc(code: u32) -> String {
    String::from_utf8_lossy(&code.to_be_bytes()).into_owned()
}

/// Print a dictionary's keys and values, which is the whole point of the
/// spike: it says which pixel format and which encoder properties are wanted.
fn dump(label: &str, dictionary: CFTypeRef) {
    // SAFETY: null or a CF object the caller passed.
    let Some(entries) = (unsafe { corefoundation::collections::dictionary(dictionary) }) else {
        eprintln!("rosemary: spike: {label}: none");
        return;
    };
    for (key, value) in entries.entries() {
        eprintln!(
            "rosemary: spike: {label}: {} = {}",
            describe(*key),
            describe(*value)
        );
    }
}

/// One CF value as text, for [`dump`].
pub(crate) fn describe(object: CFTypeRef) -> String {
    // A key is a string, and reading one needs no -description to be bound.
    // SAFETY: null or a CF object from a dictionary this runtime holds.
    if let Some(text) = unsafe { corefoundation::string::as_string(object) } {
        return String::from_utf8_lossy(&text.utf8()).into_owned();
    }
    // SAFETY: null or a CF object from a dictionary this runtime holds.
    let description = unsafe { corefoundation::api::CFCopyDescription(object) };
    // SAFETY: null or a string the call above made.
    let text = unsafe { corefoundation::string::as_string(description) }
        .map_or_else(|| "(null)".to_string(), |s| {
            String::from_utf8_lossy(&s.utf8()).into_owned()
        });
    if !description.is_null() {
        // SAFETY: the copy above is this call's own.
        unsafe { corefoundation::api::CFRelease(description) };
    }
    text
}

/// A pool built from the caller's source attributes, with the size and a
/// pixel format filled in when they are not already there.
pub(crate) fn pool_for(source: CFTypeRef, width: i32, height: i32) -> CFTypeRef {
    // SAFETY: null or the dictionary the session was created with.
    let existing = unsafe { corefoundation::collections::dictionary(source) };
    let mut pairs: Vec<(CFTypeRef, CFTypeRef)> =
        existing.map(|d| d.entries().to_vec()).unwrap_or_default();

    let has = |pairs: &[(CFTypeRef, CFTypeRef)], name: &str| {
        pairs.iter().any(|(key, _)| describe(*key) == name)
    };
    let number = |value: i64| {
        corefoundation::collections::new_number(corefoundation::collections::Number::Integer(value))
    };
    let string = |text: &str| corefoundation::string::from_bytes(text.as_bytes(), false);
    if !has(&pairs, "Width") {
        pairs.push((string("Width"), number(i64::from(width))));
    }
    if !has(&pairs, "Height") {
        pairs.push((string("Height"), number(i64::from(height))));
    }
    if !has(&pairs, "PixelFormatType") {
        // '420v', the biplanar video-range NV12 an H.264 encoder wants.
        pairs.push((string("PixelFormatType"), number(0x3432_3076)));
    }
    let attributes = corefoundation::collections::new_dictionary(
        &pairs,
        corefoundation::callbacks::Policy::from_type_callbacks(),
        corefoundation::callbacks::Policy::from_type_callbacks(),
        false,
    );
    let mut pool: CFTypeRef = std::ptr::null();
    // SAFETY: a dictionary this call just made, and a local out parameter.
    let status = unsafe {
        corevideo::pixel_buffer::CVPixelBufferPoolCreate(
            std::ptr::null(),
            std::ptr::null(),
            attributes,
            &mut pool,
        )
    };
    if status != 0 {
        return std::ptr::null();
    }
    pool
}

/// `VTCompressionSessionCreate`: refused, because nothing here encodes video.
///
/// Answered rather than left unbound, which is what a screen recorder crashed
/// on: an unbound slot is not a function, and the encode path went on to write
/// a frame through what it was handed. A refusal at the session is what a Mac
/// with no encoder for the format answers, and every caller has to handle it.
///
/// The session is written first: a caller that ignores the status still reads
/// it back, and nil is the only answer that does not become a wild pointer.
pub unsafe extern "C" fn VTCompressionSessionCreate(
    _allocator: CFAllocatorRef,
    _width: i32,
    _height: i32,
    _codecType: u32,
    _encoderSpecification: CFDictionaryRef,
    _sourceImageBufferAttributes: CFDictionaryRef,
    _compressedDataAllocator: CFAllocatorRef,
    _outputCallback: *const std::ffi::c_void,
    _outputCallbackRefCon: *mut std::ffi::c_void,
    compressionSessionOut: *mut VTCompressionSessionRef,
) -> OSStatus {
    if !compressionSessionOut.is_null() {
        // SAFETY: the caller's out parameter, written before any refusal.
        unsafe { *compressionSessionOut = std::ptr::null_mut() };
    }
    if spiking() {
        dump("spec", _encoderSpecification);
        dump("srcattrs", _sourceImageBufferAttributes);
    }
    if compressionSessionOut.is_null() {
        return kVTCouldNotFindVideoEncoderErr;
    }
    // SAFETY: the guest's callback has VideoToolbox's output signature.
    let callback = unsafe { std::mem::transmute::<*const std::ffi::c_void, Option<crate::encode::OutputCallback>>(_outputCallback) };
    let Some(session) = crate::encode::create(
        _width,
        _height,
        _sourceImageBufferAttributes,
        callback,
        _outputCallbackRefCon,
    ) else {
        return kVTCouldNotFindVideoEncoderErr;
    };
    // SAFETY: the caller's out parameter.
    unsafe { *compressionSessionOut = session as VTCompressionSessionRef };
    0
}

pub unsafe extern "C" fn VTCompressionSessionEncodeFrame(
    _session: VTCompressionSessionRef,
    _imageBuffer: CFTypeRef,
    _presentationTimeStamp: CMTime,
    _duration: CMTime,
    _frameProperties: CFDictionaryRef,
    _sourceFrameRefcon: *mut std::ffi::c_void,
    infoFlagsOut: *mut VTEncodeInfoFlags,
) -> OSStatus {
    if !infoFlagsOut.is_null() {
        // SAFETY: the caller's out parameter.
        unsafe { *infoFlagsOut = 0 };
    }
    match crate::encode::session(_session as CFTypeRef) {
        Some(session) => session.encode(
            _imageBuffer,
            _presentationTimeStamp,
            _duration,
            _sourceFrameRefcon,
        ),
        None => kVTInvalidSessionErr,
    }
}

/// `VTCompressionSessionGetPixelBufferPool`: nil, as a session that cannot
/// encode has no pool to hand out.
pub unsafe extern "C" fn VTCompressionSessionGetPixelBufferPool(
    _session: VTCompressionSessionRef,
) -> CFTypeRef {
    let pool = match crate::encode::session(_session as CFTypeRef) {
        Some(session) => session.pool(),
        None => std::ptr::null(),
    };
    if pool.is_null() {
        eprintln!("rosemary: videotoolbox: no pixel buffer pool for this session");
    }
    pool
}

pub unsafe extern "C" fn VTCompressionSessionCompleteFrames(
    _session: VTCompressionSessionRef,
    _completeUntilPresentationTimeStamp: CMTime,
) -> OSStatus {
    match crate::encode::session(_session as CFTypeRef) {
        Some(session) => session.complete(),
        None => kVTInvalidSessionErr,
    }
}

pub unsafe extern "C" fn VTCompressionSessionPrepareToEncodeFrames(
    _session: VTCompressionSessionRef,
) -> OSStatus {
    match crate::encode::session(_session as CFTypeRef).is_some() {
        true => 0,
        false => kVTInvalidSessionErr,
    }
}

pub unsafe extern "C" fn VTCompressionSessionInvalidate(_session: VTCompressionSessionRef) {
    if let Some(session) = crate::encode::session(_session as CFTypeRef) {
        session.invalidate();
    }
}

/// `VTCopyVideoEncoderList`: no encoders, and an empty list rather than one
/// the caller must not read.
pub unsafe extern "C" fn VTCopyVideoEncoderList(
    _options: CFDictionaryRef,
    listOfVideoEncodersOut: *mut CFTypeRef,
) -> OSStatus {
    if !listOfVideoEncodersOut.is_null() {
        // SAFETY: the caller's out parameter.
        unsafe { *listOfVideoEncodersOut = std::ptr::null() };
    }
    kVTCouldNotFindVideoEncoderErr
}

exports::exports! {
    functions {
        "VTCompressionSessionCreate" => VTCompressionSessionCreate,
        "VTCompressionSessionEncodeFrame" => VTCompressionSessionEncodeFrame,
        "VTCompressionSessionGetPixelBufferPool" => VTCompressionSessionGetPixelBufferPool,
        "VTCompressionSessionCompleteFrames" => VTCompressionSessionCompleteFrames,
        "VTCompressionSessionPrepareToEncodeFrames" => VTCompressionSessionPrepareToEncodeFrames,
        "VTCompressionSessionInvalidate" => VTCompressionSessionInvalidate,
        "VTCopyVideoEncoderList" => VTCopyVideoEncoderList,
        "VTDecompressionSessionCreate" => VTDecompressionSessionCreate,
        "VTDecompressionSessionDecodeFrame" => VTDecompressionSessionDecodeFrame,
        "VTDecompressionSessionInvalidate" => VTDecompressionSessionInvalidate,
        "VTDecompressionSessionWaitForAsynchronousFrames" => VTDecompressionSessionWaitForAsynchronousFrames,
        "VTDecompressionSessionCanAcceptFormatDescription" => VTDecompressionSessionCanAcceptFormatDescription,
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// The contract that matters: a caller which ignores the status still
    /// reads the session back, and it has to be nil rather than whatever the
    /// variable held.
    #[test]
    fn creating_a_compression_session_refuses_and_leaves_no_session() {
        let mut session: VTCompressionSessionRef = usize::MAX as *mut std::ffi::c_void;
        // SAFETY: every pointer argument is null or the local out parameter.
        let status = unsafe {
            VTCompressionSessionCreate(
                std::ptr::null(),
                2560,
                1440,
                u32::from_be_bytes(*b"avc1"),
                std::ptr::null(),
                std::ptr::null(),
                std::ptr::null(),
                std::ptr::null(),
                std::ptr::null_mut(),
                &mut session,
            )
        };
        assert_eq!(status, kVTCouldNotFindVideoEncoderErr);
        assert!(session.is_null());

        // SAFETY: a null session is what the refusal above hands back.
        let pool = unsafe { VTCompressionSessionGetPixelBufferPool(std::ptr::null_mut()) };
        assert!(pool.is_null());
    }

    #[test]
    fn copying_the_encoder_list_leaves_no_list() {
        let mut list: CFTypeRef = usize::MAX as *const std::ffi::c_void;
        // SAFETY: the out parameter is the local above.
        let status = unsafe { VTCopyVideoEncoderList(std::ptr::null(), &mut list) };
        assert_eq!(status, kVTCouldNotFindVideoEncoderErr);
        assert!(list.is_null());
    }
}
