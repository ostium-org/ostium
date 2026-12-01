import { expect, test, vi } from 'vitest';
import { updateUserRole } from '@/services/admin-management';
import { request } from '@/services/api';

vi.mock('@/services/api', async (importOriginal) => ({
  ...(await importOriginal<typeof import('@/services/api')>()),
  request: vi.fn(),
}));

test('sends the selected role to the selected user’s endpoint', async () => {
  const id = '00000000-0000-4000-8000-000000000071';
  vi.mocked(request).mockResolvedValueOnce({ detail: 'Role updated' });

  await updateUserRole(id, 'manager');

  expect(request).toHaveBeenCalledWith(`/api/v1/auth/users/${id}/role`, {
    method: 'POST',
    body: { role: 'manager' },
  });
});

test('reports failure when the server refuses a role change', async () => {
  const refusal = new Error('Admin access required');
  vi.mocked(request).mockRejectedValueOnce(refusal);

  await expect(updateUserRole('test-user', 'manager')).rejects.toBe(refusal);
});
