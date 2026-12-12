//! THROWAWAY DIAGNOSTIC. Delete this file and its `exports` group together.
//!
//! The seven entry points a recorder reaches for that nothing here implements,
//! bound so that they report being called instead of leaving an empty slot.
//! The question they answer is what a program's recorder asks for, and in what
//! order, which is what deciding how to build the real thing needs.
//!
//! These belong in `corevideo` and `coremedia` once they do anything; they are
//! here so that the whole spike is one file.
#![allow(non_snake_case)]

use crate::types::OSStatus;
use corefoundation::base::CFTypeRef;

fn say(what: &str) {
    if crate::compression::spiking() {
        eprintln!("rosemary: spike: {what}");
    }
}

pub unsafe extern "C" fn CMVideoFormatDescriptionCreate(
    _allocator: CFTypeRef,
    codecType: u32,
    width: i32,
    height: i32,
    _extensions: CFTypeRef,
    formatDescriptionOut: *mut CFTypeRef,
) -> OSStatus {
    say(&format!(
        "CMVideoFormatDescriptionCreate {width}x{height} codec {}",
        crate::compression::fourcc(codecType)
    ));
    if !formatDescriptionOut.is_null() {
        // SAFETY: the caller's out parameter.
        unsafe { *formatDescriptionOut = std::ptr::null() };
    }
    -12712
}

pub unsafe extern "C" fn CMCopyDictionaryOfAttachments(
    _allocator: CFTypeRef,
    _target: CFTypeRef,
    _attachmentMode: u32,
) -> CFTypeRef {
    say("CMCopyDictionaryOfAttachments");
    std::ptr::null()
}

pub unsafe extern "C" fn CMVideoFormatDescriptionCreateFromHEVCParameterSets(
    _allocator: CFTypeRef,
    parameterSetCount: usize,
    _parameterSetPointers: *const *const u8,
    _parameterSetSizes: *const usize,
    _NALUnitHeaderLength: i32,
    _extensions: CFTypeRef,
    formatDescriptionOut: *mut CFTypeRef,
) -> OSStatus {
    say(&format!(
        "CMVideoFormatDescriptionCreateFromHEVCParameterSets count {parameterSetCount}"
    ));
    if !formatDescriptionOut.is_null() {
        // SAFETY: the caller's out parameter.
        unsafe { *formatDescriptionOut = std::ptr::null() };
    }
    -12712
}

pub unsafe extern "C" fn CMVideoFormatDescriptionGetHEVCParameterSetAtIndex(
    _videoDesc: CFTypeRef,
    _parameterSetIndex: usize,
    _parameterSetPointerOut: *mut *const u8,
    _parameterSetSizeOut: *mut usize,
    _parameterSetCountOut: *mut usize,
    _NALUnitHeaderLengthOut: *mut i32,
) -> OSStatus {
    say("CMVideoFormatDescriptionGetHEVCParameterSetAtIndex");
    -12712
}

exports::exports! {
    functions {
        "CMVideoFormatDescriptionCreate" => CMVideoFormatDescriptionCreate,
        "CMCopyDictionaryOfAttachments" => CMCopyDictionaryOfAttachments,
        "CMVideoFormatDescriptionCreateFromHEVCParameterSets" => CMVideoFormatDescriptionCreateFromHEVCParameterSets,
        "CMVideoFormatDescriptionGetHEVCParameterSetAtIndex" => CMVideoFormatDescriptionGetHEVCParameterSetAtIndex,
    }
}
