use metal_translate::{AirInput, TargetProfile, metallib_airs, translate_cached};

fn main() -> Result<(), Box<dyn std::error::Error>> {
    let directory = std::env::args_os().nth(1).ok_or("expected a directory of metallib files")?;
    let target = TargetProfile {
        shader_int8: true,
        shader_int64: true,
        storage_buffer8_bit_access: true,
        shader_storage_image_write_without_format: true,
        variable_pointers_storage_buffer: true,
        variable_pointers: true,
        demote_to_helper_invocation: true,
        ..TargetProfile::vulkan_1_3()
    };
    let mut paths: Vec<_> = std::fs::read_dir(&directory)?
        .filter_map(Result::ok)
        .map(|entry| entry.path())
        .filter(|path| path.extension().is_some_and(|kind| kind == "metallib"))
        .collect();
    paths.sort();

    let mut translated = 0usize;
    let mut refused = 0usize;
    let mut slowest: Vec<(u128, String)> = Vec::new();
    let start = std::time::Instant::now();
    for path in &paths {
        let bytes = std::fs::read(path)?;
        let began = std::time::Instant::now();
        let outcome = metallib_airs(&bytes).and_then(|airs| {
            let mut digest = 0xcbf2_9ce4_8422_2325u64;
            for air in airs {
                let library = translate_cached(AirInput::Bitcode(air), &target)?;
                for entry in &library.entries {
                    for word in &entry.words {
                        digest = (digest ^ u64::from(*word)).wrapping_mul(0x100_0000_01b3);
                    }
                }
            }
            Ok(digest)
        });
        let micros = began.elapsed().as_micros();
        let name = path.file_name().unwrap_or_default().to_string_lossy().into_owned();
        match &outcome {
            Ok(digest) => {
                translated += 1;
                if std::env::var_os("ROSEMARY_BENCH_DIGESTS").is_some() {
                    println!("digest {name} {digest:016x}");
                }
            }
            Err(failure) => {
                refused += 1;
                if std::env::var_os("ROSEMARY_BENCH_DIGESTS").is_some() {
                    println!("refused {name} {failure}");
                }
            }
        }
        slowest.push((micros, name));
    }
    let elapsed = start.elapsed();

    slowest.sort_by(|left, right| right.0.cmp(&left.0));
    println!("libraries={} translated={translated} refused={refused}", paths.len());
    println!("total={:.0}ms mean={:.2}ms", elapsed.as_secs_f64() * 1000.0, elapsed.as_secs_f64() * 1000.0 / paths.len() as f64);
    let total: u128 = slowest.iter().map(|(micros, _)| micros).sum();
    for (micros, name) in slowest.iter().take(10) {
        println!("slowest {:>8.1}ms {:>5.1}% {name}", *micros as f64 / 1000.0, 100.0 * *micros as f64 / total as f64);
    }
    let top: u128 = slowest.iter().take(50).map(|(micros, _)| micros).sum();
    println!("top50share={:.1}%", 100.0 * top as f64 / total as f64);
    Ok(())
}
