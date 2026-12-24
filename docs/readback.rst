Queries and readback
====================

Queries
-------

``createQuery`` with ``QueryType::Occlusion``, ``Samples`` or ``Time``
(``Caps::occlusionQueries``, ``sampleQueries``, ``timerQueries``), then ``beginQuery`` and
``endQuery``. ``queryResult(handle, &result, wait)`` does not block unless
``wait`` is true. Each result is handed out once.

``Occlusion`` answers 1 or 0: whether anything was visible. ``Samples`` counts the
samples that passed, which costs more; OpenGL ES does not have it.

Reading pixels
--------------

``readPixels(target, rect, rgba)``
   Blocks and writes RGBA8 rows. A default ``RenderTarget`` is the window. The
   origin is the top-left corner and the first row is the top one on every backend.

``requestReadback(target, rect)`` and ``readbackResult(handle, data)``
   The same without waiting: request now, collect later.

Reading buffers
---------------

``readBuffer(source, offset, size, data)`` blocks. ``requestBufferReadback`` is the
non-blocking form, collected with ``readbackResult``.

Release a readback handle with ``destroy``.
