pub mod annexb;
mod compression;
mod encode;
pub mod constants;
pub mod property;
pub mod spike;
pub mod types;

pub fn data_symbols() -> Vec<(String, u64)> {
    corefoundation::bootstrap();
    corefoundation::base::string_globals(compression::KEYS)
}

exports::exports! {
    groups {
        compression,
        property,
        spike,
    }
}

#[cfg(test)]
mod tests {
    /// `property` was written and never registered, so every `VTSession...`
    /// stayed unbound and a guest calling one reached an empty slot instead of
    /// this crate's refusal. The encode path had no entry points at all.
    #[test]
    fn the_encode_path_and_the_session_properties_are_exported() {
        for name in [
            "VTCompressionSessionCreate",
            "VTCompressionSessionEncodeFrame",
            "VTCompressionSessionGetPixelBufferPool",
            "VTCompressionSessionCompleteFrames",
            "VTCompressionSessionPrepareToEncodeFrames",
            "VTCompressionSessionInvalidate",
            "VTCopyVideoEncoderList",
            "VTSessionCopyProperty",
            "VTSessionSetProperty",
        ] {
            assert!(super::symbol(name).is_some(), "{name} is not exported");
        }
    }
}
