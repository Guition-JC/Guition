"""Export the predecoded LVGL artwork from the PNG inputs using Pillow."""

from pathlib import Path
from struct import iter_unpack, pack_into

from PIL import Image, ImageChops, ImageDraw, ImageOps


ROOT = Path(__file__).resolve().parent
FILTER = Image.Resampling.LANCZOS
ICON_NAMES = (
    "image_serial", "image_video", "img_aichat", "img_calculator", "img_clock",
    "img_ethernet", "img_gpio", "img_i2ctools", "img_music", "img_pcmonitor",
    "img_picture", "img_setting", "img_spectrum", "img_test", "img_touch",
    "img_usbstick", "img_wifi",
)


def encode_rgb565a8(image):
    pixels = image.convert("RGBA")
    rgb = bytearray(pixels.width * pixels.height * 2)
    for index, (red, green, blue, _) in enumerate(iter_unpack("4B", pixels.tobytes())):
        color = ((red >> 3) << 11) | ((green >> 2) << 5) | (blue >> 3)
        pack_into("<H", rgb, index * 2, color)
    return rgb + pixels.getchannel("A").tobytes()


def export_icons(directory, icon_size):
    with (directory / "tech_desktop_icons.bin").open("wb") as output:
        for name in ICON_NAMES:
            with Image.open(directory / "icon" / f"{name}.png") as image:
                if image.size != (icon_size, icon_size):
                    raise ValueError(f"{image.filename} must be {icon_size} × {icon_size}")
                output.write(encode_rgb565a8(image))


def record_and_label(disc_size, album_size):
    with Image.open(ROOT / "music" / "disc.png") as source:
        record = source.convert("RGBA").resize((disc_size, disc_size), FILTER)

    start = (disc_size - album_size) // 2
    end = start + album_size
    label = record.crop((start, start, end, end))

    # The label and real cover share a layer beneath the record.
    supersample = 4
    mask = Image.new("L", (disc_size * supersample, disc_size * supersample))
    inset = (start + 2) * supersample
    outer = (end - 2) * supersample - 1
    ImageDraw.Draw(mask).ellipse((inset, inset, outer, outer), fill=255)
    mask = mask.resize(record.size, FILTER)
    record.putalpha(ImageChops.multiply(record.getchannel("A"), ImageOps.invert(mask)))
    return record, label


def tonearm_for_panel(disc_size, canvas_width, pivot):
    with Image.open(ROOT / "music" / "tonearm.png") as source:
        sprite = source.convert("RGBA")

    # Align the illustrated pivot to the widget's rotation center.
    pivot_x, pivot_y = pivot
    mount_y = 67
    width = 46
    mount = sprite.crop((0, 0, sprite.width, mount_y)).resize((width, pivot_y), FILTER)
    shaft = sprite.crop((0, mount_y, sprite.width, sprite.height)).resize(
        (width, disc_size - pivot_y), FILTER
    )
    arm = Image.new("RGBA", (canvas_width, disc_size))
    left = pivot_x - width // 2
    arm.paste(mount, (left, 0))
    arm.paste(shaft, (left, pivot_y))
    # The sprite's resting tilt puts the stylus above the center during playback.
    return arm.rotate(-17.5, Image.Resampling.BICUBIC, center=pivot)


def export_music(directory, disc_size, album_size, arm_width, arm_pivot):
    record, label = record_and_label(disc_size, album_size)
    arm = tonearm_for_panel(disc_size, arm_width, arm_pivot)
    with (directory / "tech_music_artwork.bin").open("wb") as output:
        for image in (label, record, arm):
            output.write(encode_rgb565a8(image))


if __name__ == "__main__":
    for resolution, icon_size, disc_size, album_size, arm_width, arm_pivot in (
        ("800x480", 82, 256, 158, 128, (101, 20)),
        ("1024x600", 112, 304, 188, 143, (120, 24)),
    ):
        directory = ROOT / resolution
        export_icons(directory, icon_size)
        export_music(directory, disc_size, album_size, arm_width, arm_pivot)
