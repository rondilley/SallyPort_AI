/*
 * SallyActivity.java - the Android activity of a SallyPort port (FR-07).
 *
 * SDL3 is linked statically into libmain.so, so the APK has no libSDL3.so.
 * The SDL3 default loads "SDL3" and then "main". This class loads only
 * "main", which holds SDL3, the runtime, libsally and the translated code.
 */
package org.sallyport.app;

import org.libsdl.app.SDLActivity;

public class SallyActivity extends SDLActivity {
    @Override
    protected String[] getLibraries() {
        return new String[] { "main" };
    }
}
