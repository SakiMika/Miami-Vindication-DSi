// Collapse nearby source positions. Keep each surviving corner's atlas
// coordinate, including where the original mesh splits a texture seam.
function simplify(points, indices, target, maxCell, minimumFraction = .7) {
  let best;
  for (let cell = maxCell / 40; cell <= maxCell; cell += maxCell / 40) {
    for (const bias of [0, .25, .5, .75]) {
      const groups = new Map();
      const keys = points.map((p, i) => {
        const key = p.map(v => Math.floor(v / cell + bias)).join(',');
        if (!groups.has(key)) groups.set(key, []);
        groups.get(key).push(i);
        return key;
      });
      const reps = new Map();
      let error = 0;
      for (const [key, group] of groups) {
        const center = points[group[0]].map((_, axis) =>
          group.reduce((sum, i) => sum + points[i][axis], 0) / group.length);
        const dist = (a, b) => a.reduce((sum, n, k) => sum + (n - b[k]) ** 2, 0);
        const rep = group.reduce((a, b) => dist(points[a], center) < dist(points[b], center) ? a : b);
        error += group.reduce((sum, i) => sum + dist(points[rep], points[i]), 0);
        reps.set(key, rep);
      }
      const seen = new Set(), faces = [];
      for (let i = 0; i + 2 < indices.length; i += 3) {
        const corners = indices.slice(i, i + 3).map(source => ({source, rep: reps.get(keys[source])}));
        const ids = corners.map(c => c.rep).sort((a, b) => a - b);
        if (ids[0] === ids[1] || ids[1] === ids[2]) continue;
        const key = ids.join(',');
        if (seen.has(key)) continue;
        seen.add(key);
        faces.push(corners);
      }
      if (faces.length <= target && faces.length >= target * minimumFraction &&
          (!best || error < best.error)) best = {faces, error};
    }
  }
  if (!best) throw new Error('Failed to simplify mesh to ' + target + ' triangles');
  return best.faces;
}

module.exports = {simplify};
