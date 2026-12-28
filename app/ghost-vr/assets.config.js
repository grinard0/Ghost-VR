// The interface sizes draw text at any of these sizes (src/ui/look.js). Game names come in many languages, so the Latin
// set is extended; other scripts use textFonts.
import {TEXT_SIZES, TITLE_SIZES} from './src/ui/sizes.js';

const glyphs = {glyphs: 'latin-ext', extraGlyphs: '…·•→←✓✕×–’‘“”□△○★☆‹›|±'};
export default {fonts: {
  'Inter-Regular': {...glyphs, sizes: TEXT_SIZES}, 'Inter-Medium': {...glyphs, sizes: TEXT_SIZES}, 'Inter-SemiBold': {...glyphs, sizes: TEXT_SIZES},
  'Outfit-SemiBold': {...glyphs, sizes: TITLE_SIZES},
}};
