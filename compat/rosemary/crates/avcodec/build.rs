use std::path::Path;

fn main() {
    println!("cargo:rerun-if-changed=src/shim.c");
    println!("cargo:rerun-if-env-changed=TUXBLOX_FFMPEG_INCLUDE");
    let include = std::env::var("TUXBLOX_FFMPEG_INCLUDE")
        .unwrap_or_else(|_| "/ffmpeg-include".to_owned());
    let mut build = cc::Build::new();
    build.file("src/shim.c");
    // Without the headers the shim still builds, and every call reports
    // the encoders as unavailable rather than failing the whole build.
    match Path::new(&include).join("libavcodec/avcodec.h").is_file() {
        true => {
            build.include(&include);
        }
        false => {
            println!("cargo:warning=ffmpeg headers absent, recorder encoders disabled");
            build.define("TBX_NO_FFMPEG", None);
        }
    }
    build.compile("tbxavcodec");
}
