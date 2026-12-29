"""Export a selected glTF material with a registered linear-HDR emission binding."""
import argparse
import json
from pathlib import Path

if not __package__:
    import sys
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    __package__ = "cli.assets"

from .convert_material_semantics import emission_profile, read_asset, slots


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--model', required=True, type=Path)
    parser.add_argument('--slot', required=True, help='Stable source material slot')
    parser.add_argument('--image-uuids', type=Path, help='Source image index to registered asset UUID')
    parser.add_argument('--emission-asset', required=True, help='Registered emission image UUID')
    parser.add_argument('--linear-rgb', type=float, nargs=3, required=True)
    parser.add_argument('--base-color-asset', help='Registered sRGB base color image UUID')
    parser.add_argument('--base-color-factor', type=float, nargs=4, help='Linear RGBA multiplier for base color')
    parser.add_argument('--output', type=Path, required=True, help='New .azurematerial file')
    args = parser.parse_args()
    try:
        model, _ = read_asset(args.model)
        identities = slots(model)
        if args.slot not in identities:
            raise ValueError(f'Unknown material slot {args.slot}')
        images = json.loads(args.image_uuids.read_bytes()) if args.image_uuids else {}
        material = model['materials'][identities.index(args.slot)]
        profile = emission_profile(material, model, images, args.emission_asset, args.linear_rgb,
                                   base_color_asset=args.base_color_asset, base_color_factor=args.base_color_factor)
        content = json.dumps(profile, indent=2, ensure_ascii=False) + '\n'
        with args.output.open('x', encoding='utf-8') as output:
            output.write(content)
    except (KeyError, ValueError, OSError) as error:
        parser.exit(2, f'{error}\n')


if __name__ == '__main__':
    main()
