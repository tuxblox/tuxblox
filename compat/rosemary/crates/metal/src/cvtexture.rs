//! CoreVideo's Metal texture cache, over the image behind a capture buffer.
//!
//! Lives here rather than in CoreVideo because the texture it hands back is
//! a Metal object over a Vulkan image, and this is the crate that owns both.

use corefoundation::base::CFTypeRef;
use objc::class::Class;
use objc::object::Id;

use crate::gpu::Gpu;

const SUCCESS: i32 = 0;
const INVALID_ARGUMENT: i32 = -6661;
const ALLOCATION_FAILED: i32 = -6662;
/// `kCVReturnPixelBufferNotMetalCompatible`.
const NOT_METAL_COMPATIBLE: i32 = -6684;

struct Cache {
    gpu: &'static Gpu,
}

fn class() -> &'static Class {
    static CLASS: std::sync::OnceLock<usize> = std::sync::OnceLock::new();
    let addr = *CLASS.get_or_init(|| {
        corefoundation::bootstrap();
        let class = corefoundation::boxed::register::<Cache>(c"__NSCVMetalTextureCache", None, true);
        objc::class::ptr(class) as usize
    });
    // SAFETY: the registered class lives for the process.
    unsafe { &*(addr as *const Class) }
}

fn cache<'a>(object: CFTypeRef) -> Option<&'a Cache> {
    if object.is_null() {
        return None;
    }
    // SAFETY: the caller holds a live CF object; its class is checked first.
    unsafe { corefoundation::boxed::contents::<Cache>(object, class()) }.map(|c| &*c)
}

/// # Safety
/// Called through the CoreVideo framework ABI.
pub unsafe extern "C" fn CVMetalTextureCacheCreate(
    _allocator: CFTypeRef,
    _cache_attributes: CFTypeRef,
    device: Id,
    _texture_attributes: CFTypeRef,
    out: *mut CFTypeRef,
) -> i32 {
    if out.is_null() {
        return INVALID_ARGUMENT;
    }
    // SAFETY: the caller's obligation.
    unsafe { *out = std::ptr::null() };
    let Some(gpu) = crate::gpu_of_device(device) else {
        return INVALID_ARGUMENT;
    };
    let object = corefoundation::boxed::make(class(), Cache { gpu });
    if object.is_null() {
        return ALLOCATION_FAILED;
    }
    // SAFETY: the caller's obligation.
    unsafe { *out = object };
    SUCCESS
}

/// # Safety
/// Called through the CoreVideo framework ABI.
#[allow(clippy::too_many_arguments)]
pub unsafe extern "C" fn CVMetalTextureCacheCreateTextureFromImage(
    _allocator: CFTypeRef,
    texture_cache: CFTypeRef,
    source: CFTypeRef,
    _texture_attributes: CFTypeRef,
    _pixel_format: u64,
    _width: usize,
    _height: usize,
    _plane: usize,
    out: *mut CFTypeRef,
) -> i32 {
    if out.is_null() {
        return INVALID_ARGUMENT;
    }
    // SAFETY: the caller's obligation.
    unsafe { *out = std::ptr::null() };
    let Some(cache) = cache(texture_cache) else {
        return INVALID_ARGUMENT;
    };
    // SAFETY: the caller states this is a CVPixelBuffer.
    let surface = unsafe { corevideo::pixel_buffer::CVPixelBufferGetIOSurface(source) };
    if surface.is_null() {
        return NOT_METAL_COMPATIBLE;
    }
    let adopted = iosurface::with_allocation(surface, |allocation| {
        let exported = allocation.handle.downcast_ref::<crate::gpu::export::Exported>()?;
        Some(crate::resource::texture::adopt_image(
            cache.gpu,
            surface as Id,
            exported.image(),
            ash::vk::Format::B8G8R8A8_UNORM,
            exported.width(),
            exported.height(),
        ))
    });
    match adopted.flatten() {
        Some(texture) if !texture.is_null() => {
            // The cache's texture is the Metal texture: CoreVideo's wrapper
            // adds nothing this runtime's callers ask for.
            // shortcut: no CVMetalTexture type, upgrade if a guest queries one.
            // SAFETY: the caller's obligation.
            unsafe { *out = texture as CFTypeRef };
            SUCCESS
        }
        _ => NOT_METAL_COMPATIBLE,
    }
}

/// # Safety
/// Called through the CoreVideo framework ABI.
pub unsafe extern "C" fn CVMetalTextureGetTexture(image: CFTypeRef) -> Id {
    image as Id
}

/// # Safety
/// Called through the CoreVideo framework ABI.
pub unsafe extern "C" fn CVMetalTextureCacheFlush(_cache: CFTypeRef, _options: u64) {}

pub(crate) mod entries {
    use super::{
        CVMetalTextureCacheCreate, CVMetalTextureCacheCreateTextureFromImage,
        CVMetalTextureCacheFlush, CVMetalTextureGetTexture,
    };

    ::exports::exports! {
        functions {
            "CVMetalTextureCacheCreate" => CVMetalTextureCacheCreate,
            "CVMetalTextureCacheCreateTextureFromImage" => CVMetalTextureCacheCreateTextureFromImage,
            "CVMetalTextureGetTexture" => CVMetalTextureGetTexture,
            "CVMetalTextureCacheFlush" => CVMetalTextureCacheFlush,
        }
    }
}
