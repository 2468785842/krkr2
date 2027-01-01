package org.github.krkr2.win32dialog;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertThrows;

import org.junit.Test;

public class Win32DialogTest {
    @Test
    public void preservesRgbaChannelsAndRowOrder() {
        byte[] rgba = {
                -1, 0, 0, -1,    0, 0, -1, -1,
                1, -128, 3, 64,  -1, -34, -2, 0
        };
        assertArrayEquals(new int[]{0xffff0000, 0xff0000ff, 0x40018003, 0x00ffdefe},
                Win32Dialog.toArgb(rgba, 2, 2));
    }

    @Test
    public void rejectsTruncatedAndOverflowedBitmapDimensions() {
        assertThrows(IllegalArgumentException.class, () -> Win32Dialog.toArgb(new byte[15], 2, 2));
        assertThrows(IllegalArgumentException.class, () -> Win32Dialog.toArgb(new byte[0], 65536, 65536));
    }
}
