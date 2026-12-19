// Undo/Redo history stack & specimen batch/set helpers for Bayesian Parameter Studio
// Pure JavaScript UMD module (browser WebView2 + Node.js).

(function (root, factory) {
    if (typeof module === 'object' && module.exports) {
        module.exports = factory();
    } else {
        root.StudioHistory = factory();
    }
}(typeof self !== 'undefined' ? self : this, function () {
    'use strict';

    function deepClone(obj) {
        return obj == null ? obj : JSON.parse(JSON.stringify(obj));
    }

    function createHistory(maxDepth) {
        const limit = Math.max(1, Math.floor(Number(maxDepth) || 50));
        const undoStack = [];
        const redoStack = [];

        return {
            push(label, payload, meta) {
                undoStack.push({
                    label: String(label || 'Edit'),
                    payload: deepClone(payload),
                    meta: meta != null ? deepClone(meta) : null
                });
                if (undoStack.length > limit) {
                    undoStack.shift();
                }
                redoStack.length = 0;
            },

            undo(currentPayload) {
                if (undoStack.length === 0) return null;
                const entry = undoStack.pop();
                redoStack.push({
                    label: entry.label,
                    payload: deepClone(currentPayload),
                    meta: entry.meta != null ? deepClone(entry.meta) : null
                });
                return {
                    label: entry.label,
                    payload: deepClone(entry.payload),
                    meta: entry.meta != null ? deepClone(entry.meta) : null
                };
            },

            redo(currentPayload) {
                if (redoStack.length === 0) return null;
                const entry = redoStack.pop();
                undoStack.push({
                    label: entry.label,
                    payload: deepClone(currentPayload),
                    meta: entry.meta != null ? deepClone(entry.meta) : null
                });
                if (undoStack.length > limit) {
                    undoStack.shift();
                }
                return {
                    label: entry.label,
                    payload: deepClone(entry.payload),
                    meta: entry.meta != null ? deepClone(entry.meta) : null
                };
            },

            canUndo() { return undoStack.length > 0; },
            canRedo() { return redoStack.length > 0; },
            undoCount() { return undoStack.length; },
            redoCount() { return redoStack.length; },
            peekUndoLabel() { return undoStack.length > 0 ? undoStack[undoStack.length - 1].label : ''; },
            peekRedoLabel() { return redoStack.length > 0 ? redoStack[redoStack.length - 1].label : ''; },
            clear() {
                undoStack.length = 0;
                redoStack.length = 0;
            }
        };
    }

    function removeSampleById(samples, id) {
        const target = Number(id);
        return (Array.isArray(samples) ? samples : []).filter(s => Number(s.id) !== target);
    }

    function removeBatch(samples, batchNum) {
        const target = Number(batchNum);
        return (Array.isArray(samples) ? samples : []).filter(s => Number(s.batch || 1) !== target);
    }

    function summarizeBatches(samples, isContextual) {
        const map = new Map();
        for (const s of (Array.isArray(samples) ? samples : [])) {
            const b = Number(s.batch || 1);
            if (!map.has(b)) {
                map.set(b, { batch: b, count: 0, scoredCount: 0, source: s.source || '' });
            }
            const info = map.get(b);
            info.count += 1;
            const hasScore = isContextual
                ? Object.values(s.spanScores || {}).some(v => typeof v === 'number' && Number.isFinite(v))
                : (typeof s.score === 'number' && Number.isFinite(s.score));
            if (hasScore) info.scoredCount += 1;
            if (!info.source && s.source) info.source = s.source;
        }
        return Array.from(map.values()).sort((a, b) => a.batch - b.batch);
    }

    return {
        deepClone,
        createHistory,
        removeSampleById,
        removeBatch,
        summarizeBatches
    };
}));
