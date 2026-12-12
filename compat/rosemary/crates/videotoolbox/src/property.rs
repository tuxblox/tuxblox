#![allow(non_snake_case)]

use crate::types::OSStatus;
use crate::{
    constants::{kVTParameterErr, kVTPropertyNotSupportedErr},
    types::VTSessionRef,
};
use corefoundation::{
    api::CFAllocatorRef, base::CFTypeRef, collections::CFDictionaryRef, string::CFStringRef,
};

pub unsafe extern "C" fn VTSessionSetProperty(
    _session: VTSessionRef,
    _propertyKey: CFStringRef,
    _propertyValue: CFTypeRef,
) -> OSStatus {
    if let Some(session) = crate::encode::session(_session as CFTypeRef) {
        return session.set_property(_propertyKey.cast(), _propertyValue);
    }
    if crate::compression::spiking() {
        eprintln!(
            "rosemary: spike: SetProperty {} = {}",
            crate::compression::describe(_propertyKey.cast()),
            crate::compression::describe(_propertyValue)
        );
        return 0;
    }
    kVTPropertyNotSupportedErr
}

pub unsafe extern "C" fn VTSessionCopyProperty(
    _session: VTSessionRef,
    _propertyKey: CFStringRef,
    _allocator: CFAllocatorRef,
    propertyValueOut: *mut CFTypeRef,
) -> OSStatus {
    if let Some(session) = crate::encode::session(_session as CFTypeRef) {
        return session.copy_property(_propertyKey.cast(), propertyValueOut);
    }
    if !propertyValueOut.is_null() {
        // SAFETY: the caller's out parameter.
        unsafe { *propertyValueOut = std::ptr::null() };
    }
    if crate::compression::spiking() {
        eprintln!(
            "rosemary: spike: CopyProperty {} -> refused",
            crate::compression::describe(_propertyKey.cast())
        );
    }
    kVTPropertyNotSupportedErr
}

pub unsafe extern "C" fn VTSessionSetProperties(
    _session: VTSessionRef,
    _propertyDictionary: CFDictionaryRef,
) -> OSStatus {
    kVTPropertyNotSupportedErr
}

pub unsafe extern "C" fn VTSessionCopySupportedPropertyDictionary(
    _session: VTSessionRef,
    supportedPropertyDictionaryOut: *mut CFDictionaryRef,
) -> OSStatus {
    if !supportedPropertyDictionaryOut.is_null() {
        // SAFETY: the caller's out parameter.
        unsafe { *supportedPropertyDictionaryOut = std::ptr::null() };
    }
    kVTParameterErr
}

exports::exports! {
    functions {
        "VTSessionSetProperty" => VTSessionSetProperty,
        "VTSessionCopyProperty" => VTSessionCopyProperty,
        "VTSessionSetProperties" => VTSessionSetProperties,
        "VTSessionCopySupportedPropertyDictionary" => VTSessionCopySupportedPropertyDictionary,
    }
}
